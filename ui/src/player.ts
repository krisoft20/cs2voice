import { bufferOf, drop, type Spurt, type Voice } from './voicedata'

const LEAD = 0.05
const SKIP_AFTER = 1.5
const SKIP_BEFORE = 0.4
const AHEAD = 20
const BEHIND = 5
const KEEP = 60
const FADE = 0.012

type Graph = { ctx: AudioContext; master: GainNode; gains: GainNode[] }

export type Player = {
  graph: Graph | null
  voice: Voice
  volume: number
  audible: boolean[]
  playing: boolean
  from: number
  startedAt: number
  sources: { src: AudioBufferSourceNode; fade: GainNode }[]
  started: Set<Spurt>
  load: (list: Spurt[]) => Promise<void>
  skipSilence: boolean
  rate: number
}

let shared: AudioContext | null = null

export const create = (voice: Voice, load: (list: Spurt[]) => Promise<void>): Player => ({
  graph: null,
  voice,
  volume: 1,
  audible: voice.speakers.map(() => true),
  playing: false,
  from: 0,
  startedAt: 0,
  sources: [],
  started: new Set(),
  load,
  skipSilence: false,
  rate: 1,
})

const graph = (p: Player): Graph => {
  if (p.graph) return p.graph
  shared ??= new AudioContext({ sampleRate: 48000 })
  const ctx = shared
  const master = ctx.createGain()
  master.gain.value = p.volume
  master.connect(ctx.destination)
  const gains = p.audible.map(on => {
    const g = ctx.createGain()
    g.gain.value = on ? 1 : 0
    g.connect(master)
    return g
  })
  p.graph = { ctx, master, gains }
  return p.graph
}

export const now = (p: Player) => (p.playing ? p.from + (graph(p).ctx.currentTime - p.startedAt) * p.rate : p.from)

const stopSources = (p: Player) => {
  const t = p.graph ? p.graph.ctx.currentTime : 0
  for (const { src, fade } of p.sources) {
    src.onended = () => fade.disconnect()
    fade.gain.setValueAtTime(1, t)
    fade.gain.linearRampToValueAtTime(0, t + FADE)
    try {
      src.stop(t + FADE)
    } catch {
      fade.disconnect()
    }
  }
  p.sources = []
  p.started.clear()
}

const start = (p: Player, s: Spurt) => {
  const at = now(p)
  if (s.end <= at || p.started.has(s)) return
  const { ctx, gains } = graph(p)
  const buffer = bufferOf(s, ctx)
  if (!buffer) return
  const src = ctx.createBufferSource()
  src.buffer = buffer
  src.playbackRate.value = p.rate
  const fade = ctx.createGain()
  src.connect(fade)
  fade.connect(gains[s.speaker])
  const when = p.startedAt + (s.start - p.from) / p.rate
  src.start(Math.max(when, ctx.currentTime), Math.max(0, (ctx.currentTime - when) * p.rate))
  const playing = { src, fade }
  src.onended = () => {
    fade.disconnect()
    p.sources = p.sources.filter(x => x !== playing)
  }
  p.sources.push(playing)
  p.started.add(s)
}

const near = (p: Player, at: number) => p.voice.spurts.filter(s => s.end > at && s.start < at + AHEAD * p.rate)

const fill = (p: Player) => {
  const at = now(p)
  const want: Spurt[] = []
  for (const s of near(p, at)) {
    if (p.started.has(s)) continue
    if (s.audio || s.pcm) start(p, s)
    else want.push(s)
  }
  if (want.length)
    void p.load(want).then(() => {
      if (p.playing) for (const s of want) start(p, s)
    })
  trim(p, at)
}

const trim = (p: Player, at: number) => {
  for (const s of p.started) if (s.end < at - BEHIND) p.started.delete(s)
  for (const s of p.voice.spurts)
    if ((s.audio || s.pcm) && !p.started.has(s) && (s.end < at - BEHIND || s.start > at + KEEP * p.rate)) drop(s)
}

export const play = (p: Player, from = now(p)) => {
  stopSources(p)
  const { ctx } = graph(p)
  void ctx.resume()
  p.playing = true
  p.from = Math.min(Math.max(0, from), p.voice.length)
  p.startedAt = ctx.currentTime + LEAD
  fill(p)
}

export const pause = (p: Player) => {
  p.from = now(p)
  p.playing = false
  stopSources(p)
}

export const seek = (p: Player, to: number) => {
  if (p.playing) play(p, to)
  else {
    p.from = Math.min(Math.max(0, to), p.voice.length)
    trim(p, p.from)
    void p.load(near(p, p.from))
  }
}

export const setVolume = (p: Player, volume: number) => {
  p.volume = volume
  if (p.graph) p.graph.master.gain.setTargetAtTime(volume, p.graph.ctx.currentTime, 0.02)
}

export const setRate = (p: Player, rate: number) => {
  const at = now(p)
  p.rate = rate
  if (p.playing) play(p, at)
  else p.from = at
}

export const setAudible = (p: Player, speaker: number, on: boolean) => {
  p.audible[speaker] = on
  if (p.graph) p.graph.gains[speaker].gain.setTargetAtTime(on ? 1 : 0, p.graph.ctx.currentTime, 0.02)
}

export const talking = (p: Player, at: number) => p.voice.spurts.filter(s => s.start <= at && s.end > at).map(s => s.speaker)

const nextSpurt = (p: Player, at: number, audible: (speaker: number) => boolean): Spurt | null => {
  let best: Spurt | null = null
  for (const s of p.voice.spurts) if (s.start > at && audible(s.speaker) && (!best || s.start < best.start)) best = s
  return best
}

export const tick = (p: Player, audible: (speaker: number) => boolean) => {
  if (!p.playing) return
  const at = now(p)
  if (at >= p.voice.length) {
    pause(p)
    p.from = p.voice.length
    return
  }
  fill(p)
  if (!p.skipSilence) return
  if (talking(p, at).some(audible)) return
  const next = nextSpurt(p, at, audible)
  if (next && next.start - at > SKIP_AFTER) play(p, next.start - SKIP_BEFORE)
}

export const destroy = (p: Player) => {
  stopSources(p)
  p.graph?.master.disconnect()
}
