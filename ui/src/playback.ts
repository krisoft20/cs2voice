import { useEffect, useRef, useState, useSyncExternalStore } from 'react'
import * as engine from './player'
import { drop, open, type Spurt, type Voice } from './voicedata'

const DRAW_MS = 1000 / 60
const PROBE = 8
const FAST_MS = 10
const HIDDEN_MS = 250

export type Clock = { get: () => number; on: (fn: () => void) => () => void; set: (at: number) => void }

const clockOf = (): Clock => {
  let at = 0
  const subs = new Set<() => void>()
  return {
    get: () => at,
    on: fn => {
      subs.add(fn)
      return () => subs.delete(fn)
    },
    set: next => {
      if (next === at) return
      at = next
      for (const fn of subs) fn()
    },
  }
}

export const usePlayhead = (pb: Playback) => useSyncExternalStore(pb.clock.on, pb.clock.get)

export type Playback = {
  timeline: Voice | null
  ready: number
  failed: string
  clock: Clock
  playing: boolean
  skip: boolean
  rate: number
  volume: number
  muted: Set<number>
  togglePlay: () => void
  seek: (to: number) => void
  setSkip: (on: boolean) => void
  setRate: (rate: number) => void
  setVolume: (volume: number) => void
  toggle: (speakers: number[]) => void
  load: (list: Spurt[]) => Promise<void>
}

export function usePlayback(timeline: Voice | null, active: boolean): Playback {
  const [ready, setReady] = useState(0)
  const [failed, setFailed] = useState('')
  const [clock] = useState(clockOf)
  const setAt = clock.set
  const [playing, setPlaying] = useState(false)
  const [skip, setSkipState] = useState(false)
  const [rate, setRateState] = useState(1)
  const [volume, setVolumeState] = useState(() => {
    try {
      const v = parseFloat(localStorage.getItem('cs2voice.volume') ?? '')
      return Number.isFinite(v) ? Math.max(0, Math.min(1.5, v)) : 1
    } catch {
      return 1
    }
  })
  const [muted, setMuted] = useState<Set<number>>(new Set())
  const player = useRef<engine.Player | null>(null)
  const mutedRef = useRef(muted)
  mutedRef.current = muted
  const rateRef = useRef(rate)
  rateRef.current = rate
  const volumeRef = useRef(volume)
  volumeRef.current = volume
  const skipRef = useRef(skip)
  skipRef.current = skip

  const source = useRef<((list: Spurt[]) => Promise<void>) | null>(null)

  useEffect(() => {
    if (!timeline) return
    let live = true
    let done = 0
    let shown = 0
    const src = timeline.spurts.length
      ? open(timeline, () => {
          if (!live) return
          const fraction = ++done / timeline.spurts.length
          if (fraction - shown >= 0.02 || done === timeline.spurts.length) {
            shown = fraction
            setReady(fraction)
          }
        })
      : null
    const load = src ? src.load : () => Promise.resolve()
    source.current = load
    const p = engine.create(timeline, load)
    p.rate = rateRef.current
    p.skipSilence = skipRef.current
    p.volume = volumeRef.current
    setReady(timeline.spurts.length ? 0 : 1)
    setFailed('')
    setPlaying(false)
    player.current = p
    src?.envs.then(() => live && setReady(1)).catch(e => live && setFailed(String(e)))
    return () => {
      live = false
      player.current = null
      source.current = null
      engine.destroy(p)
      src?.close()
      for (const s of timeline.spurts) drop(s)
    }
  }, [timeline])

  useEffect(() => {
    if (!playing) return
    let frame = 0
    let timer = 0
    let prev = 0
    let next = 0
    const gaps: number[] = []
    const step = () => {
      const p = player.current
      if (!p) return false
      engine.tick(p, s => !mutedRef.current.has(s))
      setAt(engine.now(p))
      if (p.playing) return true
      setPlaying(false)
      return false
    }
    const paced = () => {
      if (!step()) return
      const now = performance.now()
      next = document.hidden ? now + HIDDEN_MS : Math.max(next + DRAW_MS, now)
      timer = window.setTimeout(paced, next - now)
    }
    const synced = (t: number) => {
      if (prev) gaps.push(t - prev)
      prev = t
      if (!step()) return
      if (gaps.length === PROBE && gaps.sort((a, b) => a - b)[PROBE >> 1] < FAST_MS) {
        next = performance.now() + DRAW_MS
        timer = window.setTimeout(paced, DRAW_MS)
      } else frame = requestAnimationFrame(synced)
    }
    frame = requestAnimationFrame(synced)
    const hidden = setInterval(() => {
      const p = player.current
      if (!document.hidden || !p) return
      engine.tick(p, s => !mutedRef.current.has(s))
      setAt(engine.now(p))
      if (!p.playing) setPlaying(false)
    }, HIDDEN_MS)
    return () => {
      cancelAnimationFrame(frame)
      clearTimeout(timer)
      clearInterval(hidden)
    }
  }, [playing])

  const togglePlay = () => {
    const p = player.current
    if (!p || !timeline) return
    if (p.playing) {
      engine.pause(p)
      setPlaying(false)
    } else {
      const at = clock.get()
      engine.play(p, at >= timeline.length ? 0 : at)
      setPlaying(true)
    }
  }

  const seek = (to: number) => {
    const p = player.current
    setAt(to)
    if (p) engine.seek(p, to)
  }

  const setSkip = (on: boolean) => {
    setSkipState(on)
    if (player.current) player.current.skipSilence = on
  }

  const setVolume = (v: number) => {
    setVolumeState(v)
    if (player.current) engine.setVolume(player.current, v)
    try {
      localStorage.setItem('cs2voice.volume', String(v))
    } catch {
      return
    }
  }

  const setRate = (r: number) => {
    setRateState(r)
    if (player.current) engine.setRate(player.current, r)
  }

  const toggle = (speakers: number[]) => {
    const p = player.current
    const next = new Set(muted)
    const allOn = speakers.every(s => !muted.has(s))
    for (const s of speakers) {
      if (allOn) next.add(s)
      else next.delete(s)
      if (p) engine.setAudible(p, s, !next.has(s))
    }
    setMuted(next)
  }

  const togglePlayRef = useRef(togglePlay)
  togglePlayRef.current = togglePlay
  useEffect(() => {
    if (!active) return
    const key = (e: KeyboardEvent) => {
      if (e.code !== 'Space' || (e.target as HTMLElement).tagName === 'INPUT') return
      e.preventDefault()
      togglePlayRef.current()
    }
    window.addEventListener('keydown', key)
    return () => window.removeEventListener('keydown', key)
  }, [active])

  const load = (list: Spurt[]) => source.current?.(list) ?? Promise.resolve()

  return { timeline, ready, failed, clock, playing, skip, rate, volume, muted, togglePlay, seek, setSkip, setRate, setVolume, toggle, load }
}
