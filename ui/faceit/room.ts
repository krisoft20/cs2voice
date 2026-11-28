import { FIELDS, ROOM, ROOM_LAYOUT, SEL } from './contract'
import { flagImg, hydrate } from './flags'
import { DUO, FIGHT, band, skill, streak } from './icons'
import { seen } from './live'
import { cooldown, get, later } from './net'
import { post, report } from './report'
import { st } from './state'
import { LOCALE, esc, fix, mapName, num, signedFix, tr } from './text'

type Stats = {
  n: number; wins: number; rate: number; rating: number | null; swing: number | null
  k: number | null; d: number | null; a: number | null; kd: number; kr: number; hs: number; adr: number | null
  change: number; run: number; win: boolean; form: boolean[]
  maps?: Record<string, [wins: number, played: number]>
}
type Team = { name: string; ids: string[]; nicks: string[]; elos: number[]; host?: HTMLDivElement; root?: ShadowRoot }
type Card = { nick: string; row: HTMLDivElement; rowRoot: ShadowRoot; markRoot: ShadowRoot; flag: HTMLSpanElement; flagRoot: ShadowRoot; filled: boolean; pid?: string; metFor?: string }
type Meeting = [match: string, with_: string[], against: string[], when: number, won: number, mine: number, theirs: number, map: string]
type Met = { w: Meeting[]; a: Meeting[]; total: number }
type Profile = { c: string | null; t: number | null }
type MapBox = { host: HTMLSpanElement; root: ShadowRoot; key: string; card: HTMLElement; tag?: HTMLSpanElement; tagRoot?: ShadowRoot; hint?: string }

const ROOM_CSS = `
    :host { all: initial; display: block; font-family: var(--f-font-family, var(--font-geist, Geist, system-ui, sans-serif));
      color: var(--f-white-medium, #a7a7a7); font-size: var(--f-font-size-xxs, 12px); line-height: var(--f-line-height-xxs, 16px); letter-spacing: .24px; }
    * { box-sizing: border-box; }
    .flag { display: block; width: 16px; height: 11px; border-radius: 2px; }
    .dim { color: var(--f-white-medium, #a7a7a7); }
    .num { font-variant-numeric: tabular-nums; }
    .up { color: var(--f-common-outcome-win, #05ff00); } .down { color: var(--f-common-outcome-loss, #ef0000); }
    .marks { display: inline-flex; align-items: center; gap: 8px; margin-right: 0; }
    .met-slot, .streak-slot { display: inline-flex; align-items: center; gap: 8px; }
    .marks:empty, .met-slot:empty, .streak-slot:empty, .smurf-slot:empty { display: none; }
    .smurf-slot { display: inline-flex; align-items: center; }
    .smurf { padding: 0 6px; border-radius: 4px; font-size: var(--f-font-size-xxxs, 10px); line-height: 16px; font-weight: 700; letter-spacing: .4px;
      text-transform: uppercase; color: #ffb21e; background: rgba(255, 178, 30, .12); cursor: default; }
    .tip .why { display: flex; flex-direction: column; gap: 4px; font-size: var(--f-font-size-xxs, 12px); line-height: 16px; }
    .met { display: inline-flex; align-items: center; gap: 4px; padding: 0 2px; color: var(--f-white-medium, #a7a7a7); cursor: default; }
    .met i { font-style: normal; font-size: var(--f-font-size-xxs, 12px); font-weight: 700; line-height: 14px; color: var(--f-white-full, #f1f1f1); font-variant-numeric: tabular-nums; }
    .met svg { display: block; width: 14px; height: 14px; }
    .met:hover { color: var(--f-white-full, #f1f1f1); }
    .tip { position: fixed; z-index: 2147483000; width: 300px; padding: 12px; border-radius: 8px;
      background: var(--f-surface-level-2, #1d1d1d); border: 1px solid var(--f-surface-level-3, #242424); box-shadow: var(--f-shadow-l, 0 4px 16px 4px rgba(6, 6, 6, .6));
      color: var(--f-white-full, #f1f1f1); font-size: var(--f-font-size-xs, 14px); line-height: var(--f-line-height-xs, 20px); letter-spacing: .28px; }
    .tip h5 { margin: 0; font-size: var(--f-font-size-s, 16px); line-height: 20px; font-weight: 700; }
    .tip h6 { margin: 0 0 12px; font-size: var(--f-font-size-xxs, 12px); line-height: 16px; font-weight: 400; color: var(--f-white-medium, #a7a7a7); }
    .tip .three { display: grid; grid-template-columns: 1fr 1fr 1fr; gap: 8px; }
    .tip .three div { display: flex; flex-direction: column; }
    .tip .three span { font-size: var(--f-font-size-xxs, 12px); line-height: 16px; color: var(--f-white-medium, #a7a7a7); }
    .tip .three b { font-weight: 700; }
    .tip .lastm { margin: 12px 0 4px; font-weight: 700; }
    .tip .games { display: grid; grid-template-columns: 1fr auto auto auto; gap: 0 12px; margin: 0 -6px; font-size: var(--f-font-size-xxs, 12px); line-height: 16px; }
    .tip .game { display: grid; grid-column: 1 / -1; grid-template-columns: subgrid; padding: 4px 6px; border-radius: 4px; cursor: pointer; }
    .tip .game:hover { background: var(--f-surface-level-3, #242424); }
    .tip .games b { font-weight: 400; text-align: right; }
    .tip .game.busy { opacity: .5; cursor: default; }
    .tip .hint { margin-top: 8px; font-size: var(--f-font-size-xxs, 12px); line-height: 16px; color: var(--f-white-medium, #a7a7a7); }
    .mp { display: flex; align-items: center; justify-content: space-between; width: 100%; height: 100%; }
    .mp .col { pointer-events: auto; cursor: default; }
    .mp .col.r { align-items: flex-end; }
    .mp .col b { font-weight: 700; }
    .mp .col b.edge { color: var(--f-common-outcome-win, #05ff00); }
    .mp .col > span { color: var(--f-white-medium, #a7a7a7); }
    .hint-tag { display: inline-block; padding: 0 6px; border-radius: 4px; font-size: var(--f-font-size-xxxs, 10px); line-height: 16px;
      font-weight: 700; letter-spacing: .4px; text-transform: uppercase; }
    .hint-tag.ban { color: var(--f-common-outcome-loss, #ef0000); background: rgba(239, 0, 0, .12); }
    .hint-tag.keep { color: var(--f-common-outcome-win, #05ff00); background: rgba(5, 255, 0, .1); }
    .tip.wide { width: 440px; }
    .tip .pt { display: grid; grid-template-columns: 1fr 1fr; gap: 20px; }
    .tip .pc { display: grid; grid-template-columns: 1fr auto auto; gap: 4px 10px; align-content: start; font-size: var(--f-font-size-xxs, 12px); line-height: 16px; }
    .tip .pc .tn { grid-column: 1 / -1; margin-bottom: 2px; font-weight: 700; color: var(--f-white-full, #f1f1f1); overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
    .tip .pc span { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
    .tip .pc b { font-weight: 400; text-align: right; }
    .tip .pc .none { color: var(--f-white-low, #5d5d5d); }
    .capline { display: flex; align-items: center; justify-content: space-between; gap: 8px; height: 14px; margin-left: 60px; }
    .streak { position: relative; display: inline-block; width: 20px; height: 20px; }
    .streak svg { display: block; }
    .streak i { position: absolute; right: 0; font-style: normal; font-size: 10px; line-height: 11.6px; font-variant-numeric: tabular-nums; }
    .streak.up i { top: -6px; } .streak.down i { bottom: -6px; }
    .row { padding: 2px 8px 8px; border-top: 1px solid var(--f-surface-level-3, #242424); border-radius: 0 0 4px 4px;
      background: var(--f-surface-level-1, #121212); }
    .cap { height: 14px; font-size: var(--f-font-size-xxxs, 10px); line-height: 14px; letter-spacing: .2px; }
    .cols { display: flex; justify-content: space-between; gap: 6px; margin-top: 2px; }
    .team { display: flex; flex-direction: column; align-items: flex-start; gap: 2px; margin-top: 2px; }
    .team.end { align-items: flex-end; }
    .team .sum { display: flex; align-items: center; gap: 6px; font-size: var(--f-font-size-xs, 14px); line-height: 20px; letter-spacing: .28px; color: var(--f-white-medium, #a7a7a7); }
    .team .sum b { font-weight: 700; color: var(--f-white-full, #f1f1f1); }
    .team .sum i { width: 1px; height: 14px; margin: 0 4px; background: var(--f-white-low, #5d5d5d); }
    .team .cols { justify-content: flex-start; gap: 12px; margin: 0; }
    .team .col { align-items: center; }
    .team .col b { font-size: var(--f-font-size-xs, 14px); line-height: 20px; letter-spacing: .28px; }
    .team .col b span.down { color: var(--f-common-outcome-loss, #ef0000); } .team .col b span.up { color: var(--f-common-outcome-win, #05ff00); }
    .col { display: flex; flex-direction: column; min-width: 0; }
    .row .cols { gap: 0; margin: 2px -4px 0; }
    .row .col { flex: 1 1 auto; align-items: center; padding: 0 2px; }
    .row .col b { font-size: 13px; font-weight: 700; line-height: 18px; letter-spacing: .1px; }
    .row .col > span { font-size: 9px; line-height: 11px; letter-spacing: .2px; color: var(--f-white-medium, #a7a7a7); }
    .col b { font-weight: 400; font-size: var(--f-font-size-xs, 14px); line-height: var(--f-line-height-xs, 20px); letter-spacing: .28px;
      color: var(--f-white-full, #f1f1f1); white-space: nowrap; }
    .col b.dim { color: var(--f-white-low, #5d5d5d); } .col b.down { color: var(--f-common-outcome-loss, #ef0000); } .col b.up { color: var(--f-common-outcome-win, #05ff00); }
    .col > span { font-size: var(--f-font-size-xxxs, 10px); line-height: 12px; letter-spacing: .2px; }
  `

let roomId = '', roster: Map<string, string> | null = null, cards: Card[] = [], teams: Team[] | null = null
const players = new Map<string, { at: number; p: Promise<Stats | null> }>()
const careers = new Map<string, Promise<number | null>>()
const profiles = new Map<string, Promise<Profile>>()
const decorated = new WeakMap<Element, Card>()

const won = (v: unknown) => v === true || v === 'true' || v === 1 || v === '1'
const mapKey = (m: unknown) => typeof m === 'string' ? m.toLowerCase().replace(/^de_/, '').replace(/[^a-z0-9]/g, '') : ''

// wins and matches per map, 5v5 only (wingman has its own maps)
function tally(r: any[], map: (m: any) => unknown, win: (m: any) => boolean, mode: (m: any) => unknown) {
  const out: Record<string, [number, number]> = {}
  for (const m of r) {
    const k = mapKey(map(m)), md = mode(m)
    if (!k || (typeof md === 'string' && !md.includes('5v5'))) continue
    const t = out[k] || (out[k] = [0, 0])
    t[1]++
    if (win(m)) t[0]++
  }
  return out
}

function summarize(r: any[]): Stats | null {
  const n = r.length
  if (!n) return null
  const sum = (k: string) => r.reduce((a, m) => a + (Number(m[k]) || 0), 0)
  const wins = r.filter(m => won(m.win)).length
  let run = 0
  while (run < n && won(r[run].win) === won(r[0].win)) run++
  return {
    n, wins, rate: Math.floor(wins / n * 100), rating: sum('faceit_rating') / n, swing: sum('faceit_round_swing_avg') / n * 100,
    k: sum('kills') / n, d: sum('deaths') / n, a: sum('assists') / n,
    kd: sum('kills') / Math.max(1, sum('deaths')), kr: sum('kills') / Math.max(1, sum('rounds_played')),
    hs: sum('headshots') / Math.max(1, sum('kills')) * 100, adr: sum('damage') / Math.max(1, sum('rounds_played')),
    change: r[0].elo_before + r[0].elo_delta - (r[n - 1].elo_before + r[n - 1].elo_delta), run, win: won(r[0].win), form: r.slice(0, 5).map(m => won(m.win)),
    maps: tally(r, m => m.map, m => won(m.win), m => m.game_mode),
  }
}

function summarizeOld(list: any): Stats | null {
  const r: any[] = (Array.isArray(list) ? list : []).slice(0, 30)
  const rated = r.filter(m => m.elo)
  const n = r.length
  if (!n) return null
  const sum = (k: string) => r.reduce((a, m) => a + (Number(m[k]) || 0), 0)
  const wonOld = (m: any) => m.i10 === '1'
  const wins = r.filter(wonOld).length
  let run = 0
  while (run < n && wonOld(r[run]) === wonOld(r[0])) run++
  return {
    n, wins, rate: Math.floor(wins / n * 100), rating: null, swing: null, k: null, d: null, a: null, adr: null,
    kd: sum('i6') / Math.max(1, sum('i8')), kr: sum('i6') / Math.max(1, sum('i12')),
    hs: sum('i13') / Math.max(1, sum('i6')) * 100,
    change: rated.length ? Number(rated[0].elo) - Number(rated[rated.length - 1].elo) : 0, run, win: wonOld(r[0]), form: r.slice(0, 5).map(wonOld),
    maps: tally(r, m => m.i1, wonOld, m => m.gameMode),
  }
}

const roundsUrl = (id: string) => `/api/statistics/v1/cs2/players/${id}/match-rounds?limit=30`
const retried = new Map<string, number>()

function rounds(id: string) {
  return later(roundsUrl(id)).then(j => {
    const r = j && j.payload && j.payload.cs2 && j.payload.cs2.match_rounds
    if (!Array.isArray(r)) throw new Error('shape')
    if (r.length && !FIELDS.rounds.every(k => k in r[0])) report('match rounds fields changed')
    return summarize(r)
  })
}

function keep(id: string, s: Stats | null) {
  if (s && s.n) try { localStorage.setItem('cs2v.p.' + id, JSON.stringify({ at: Date.now(), s })) } catch {}
}

// FACEIT rate limits match rounds when a room opens; the older stats show first and the full ones replace them
function retry(id: string) {
  const n = retried.get(id) || 0
  if (n >= 3) return
  retried.set(id, n + 1)
  setTimeout(() => rounds(id).then(s => {
    if (!s || !s.n) return
    keep(id, s)
    players.set(id, { at: Date.now(), p: Promise.resolve(s) })
    refill(id)
  }).catch(() => retry(id)), cooldown(roundsUrl(id)) + 2000 + n * 10000)
}

function playerStats(id: string) {
  const c = players.get(id)
  if (c && Date.now() - c.at < 600000) return c.p
  let saved: { at: number; s: Stats } | null = null
  try { saved = JSON.parse(localStorage.getItem('cs2v.p.' + id) || 'null') } catch {}
  if (saved && saved.s && saved.s.maps && Date.now() - saved.at < (saved.s.rating === null ? 120000 : 1200000)) {
    const p = Promise.resolve(saved.s)
    players.set(id, { at: saved.at, p })
    if (saved.s.rating === null) retry(id)
    return p
  }
  const p: Promise<Stats | null> = rounds(id).catch(() => later(`/api/stats/v1/stats/time/users/${id}/games/cs2?page=0&size=40`).then(summarizeOld)).then(s => {
    keep(id, s)
    if (s && s.rating === null) {
      players.set(id, { at: Date.now() - 480000, p })
      retry(id)
    }
    return s
  }).catch(() => {
    report('player stats request failed')
    players.delete(id)
    return null
  })
  players.set(id, { at: Date.now(), p })
  return p
}

// country and account creation time from one request; neither changes, so both are kept for good
function profileOf(id: string) {
  let saved: Profile | null = null
  try { saved = JSON.parse(localStorage.getItem('cs2v.u.' + id) || 'null') } catch {}
  if (saved) return Promise.resolve(saved)
  if (!profiles.has(id))
    profiles.set(id, get('/api/users/v1/users/' + id).then(j => {
      const u = j && j.payload
      const made = u && Date.parse(u.created_at || u.activated_at || '')
      const out: Profile = { c: (u && u.country) || null, t: made || null }
      if (u) try { localStorage.setItem('cs2v.u.' + id, JSON.stringify(out)) } catch {}
      return out
    }).catch(() => ({ c: null, t: null })))
  return profiles.get(id)!
}

const countryOf = (id: string) => profileOf(id).then(p => p.c)

function lifetime(id: string) {
  const key = 'cs2v.l.' + id
  let saved: { at: number; n: number } | null = null
  try { saved = JSON.parse(localStorage.getItem(key) || 'null') } catch {}
  if (saved && Date.now() - saved.at < 86400000) return Promise.resolve(saved.n)
  if (!careers.has(id))
    careers.set(id, get(`/api/stats/v1/stats/users/${id}/games/cs2`).then(j => {
      const n = j && j.lifetime && Number(j.lifetime.m1)
      if (n) try { localStorage.setItem(key, JSON.stringify({ at: Date.now(), n })) } catch {}
      return n || null
    }).catch(() => null))
  return careers.get(id)!
}

const shortId = (id: string) => String(id).slice(0, 13)
let meetings: Promise<Meeting[]> | null = null, meetingsFor = ''

function history(me: string) {
  if (meetings && meetingsFor === me) return meetings
  meetingsFor = me
  meetings = (async () => {
    const key = 'cs2v.h2.' + me
    let saved: { at: number; rows: Meeting[] } | null = null
    try { saved = JSON.parse(localStorage.getItem(key) || 'null') } catch {}
    const rows = saved && Array.isArray(saved.rows) ? saved.rows : []
    if (saved && Date.now() - saved.at < 120000) return rows
    const known = new Set(rows.map(r => r[0]))
    const iso = (t: number) => new Date(t).toISOString().replace(/\.\d+Z$/, 'Z')
    const fresh: Meeting[] = []
    let to = Date.now(), done = false
    for (let w = 0; w < 6 && !done; w++) {
      const from = to - 182 * 86400000
      let any = false
      for (let page = 0; page < 20; page++) {
        const j = await later(`/api/match-history/v5/players/${me}/history?page=${page}&size=100&to=${encodeURIComponent(iso(to))}&from=${encodeURIComponent(iso(from))}&playerId=${me}&gameId=cs2`)
        const list: any[] = (j && j.payload) || []
        if (list.length && !list[0].teams) report('match history fields changed')
        for (const m of list) {
          any = true
          if (known.has(m.matchId)) {
            done = true
            break
          }
          const sides = Object.entries<any>(m.teams || {})
          const mine = sides.find(([, t]) => (t.roster || []).some((p: any) => p.id === me))
          if (!mine) continue
          const other = sides.find(x => x !== mine)
          fresh.push([m.matchId, mine[1].roster.filter((p: any) => p.id !== me).map((p: any) => shortId(p.id)),
            sides.filter(x => x !== mine).flatMap(([, t]) => (t.roster || []).map((p: any) => shortId(p.id))),
            Math.round((Date.parse(m.finishedAt || m.startedAt) || 0) / 1000), m.winner === mine[0] ? 1 : 0,
            Number(mine[1].score) || 0, Number(other && other[1].score) || 0, (m.mapIds || [])[0] || ''])
        }
        if (done || list.length < 100) break
      }
      if (!any && w > 0) break
      to = from
    }
    const all = fresh.concat(rows).slice(0, 3000)
    try { localStorage.setItem(key, JSON.stringify({ at: Date.now(), rows: all })) } catch {}
    return all
  })().catch(() => {
    report('match history request failed')
    meetings = null
    return []
  })
  return meetings
}

function met(rows: Meeting[], pid: string, room: string): Met {
  const id = shortId(pid)
  const w: Meeting[] = [], a: Meeting[] = []
  for (const r of rows) {
    if (r[0] === room) continue
    if (r[1].includes(id)) w.push(r)
    else if (r[2].includes(id)) a.push(r)
  }
  return { w, a, total: rows.filter(r => r[0] !== room).length }
}

const UNITS: [Intl.RelativeTimeFormatUnit, number][] = [['year', 31536000], ['month', 2592000], ['week', 604800], ['day', 86400], ['hour', 3600], ['minute', 60]]
const ago = (sec: number) => {
  const d = (sec * 1000 - Date.now()) / 1000, rtf = new Intl.RelativeTimeFormat(LOCALE, { numeric: 'auto' })
  for (const [unit, s] of UNITS)
    if (Math.abs(d) >= s) return rtf.format(Math.round(d / s), unit)
  return rtf.format(0, 'minute')
}

// demo state of meetings clicked in the tooltip: getting or nodemo
const opening = new Map<string, string>()
let tipFor: (() => void) | null = null


function metTip(list: Meeting[], kind: string, total: number) {
  const wins = list.filter(r => r[4]).length
  const shown = list.slice(0, 3)
  const rows = shown.map(r => `<div class="game${opening.has(r[0]) ? ' busy' : ''}" data-match="${esc(r[0])}"><span>${esc(ago(r[3]))}</span><span>${esc(mapName(r[7]))}</span>
      <span class="num">${r[5]} / ${r[6]}</span><b class="${r[4] ? 'up' : 'down'}">${tr(r[4] ? 'win' : 'loss')}</b></div>`).join('')
  const state = shown.map(r => opening.get(r[0])).find(Boolean)
  const hint = state === 'getting' ? tr('getting') : state ? tr('unavailable') : tr('openhint')
  return `<h5>${tr(kind === 'w' ? 'teammate' : 'opponent')}</h5><h6>${tr('inlast', { n: total })}</h6>
      <div class="three num"><div><span>${tr('matches')}</span><b>${list.length}</b></div><div><span>${tr('wl')}</span><b>${wins} - ${list.length - wins}</b></div>
      <div><span>${tr('winrate')}</span><b>${Math.round(wins / list.length * 100)}%</b></div></div>
      ${rows ? `<div class="lastm">${tr('recent')}</div><div class="games">${rows}</div><div class="hint">${hint}</div>` : ''}`
}

function onDemoState(id: string, s: string) {
  if (s === 'getting') opening.set(id, s)
  else if (s === 'nodemo') {
    opening.set(id, s)
    setTimeout(() => {
      if (opening.get(id) !== 'nodemo') return
      opening.delete(id)
      if (tipFor) tipFor()
    }, 4000)
  } else opening.delete(id)
  if (tipFor) tipFor()
}

function metFill(c: Card, m: Met) {
  const slot = c.rowRoot.querySelector('.met-slot')!
  slot.innerHTML = (m.w.length ? `<span class="met" data-kind="w">${DUO}<i>${m.w.length}</i></span>` : '') +
    (m.a.length ? `<span class="met" data-kind="a">${FIGHT}<i>${m.a.length}</i></span>` : '')
  let hide = 0
  const close = () => {
    hide = setTimeout(() => {
      const tip = c.rowRoot.querySelector('.tip')
      if (tip) tip.remove()
      tipFor = null
    }, 200)
  }
  for (const el of slot.querySelectorAll<HTMLElement>('.met')) {
    const list = el.dataset.kind === 'w' ? m.w : m.a
    el.addEventListener('mouseenter', () => {
      clearTimeout(hide)
      let tip = c.rowRoot.querySelector<HTMLElement>('.tip')
      if (!tip) {
        tip = document.createElement('div')
        tip.className = 'tip'
        tip.addEventListener('mouseenter', () => clearTimeout(hide))
        tip.addEventListener('mouseleave', close)
        // keep clicks away from FACEIT's player card under the tooltip
        for (const t of ['pointerdown', 'mousedown', 'mouseup', 'pointerup']) tip.addEventListener(t, e => e.stopPropagation())
        tip.addEventListener('click', e => {
          e.stopPropagation()
          const row = (e.target as Element).closest<HTMLElement>('.game')
          const id = row && row.dataset.match
          if (!id || opening.has(id)) return
          onDemoState(id, 'getting')
          post('cs2v-open:' + id)
        })
        c.rowRoot.appendChild(tip)
      }
      const t = tip
      tipFor = () => { t.innerHTML = metTip(list, el.dataset.kind!, m.total) }
      tipFor()
      const r = el.getBoundingClientRect()
      const below = r.bottom + 8 + t.offsetHeight < innerHeight
      const top = below ? r.bottom + 8 : Math.max(8, r.top - 8 - t.offsetHeight)
      const left = Math.max(8, Math.min(innerWidth - t.offsetWidth - 8, r.right - t.offsetWidth))
      t.style.top = top + 'px'
      t.style.left = left + 'px'
      // a transformed FACEIT ancestor moves position:fixed, so correct by what was measured
      const at = t.getBoundingClientRect()
      t.style.top = 2 * top - at.top + 'px'
      t.style.left = 2 * left - at.left + 'px'
    })
    el.addEventListener('mouseleave', close)
  }
}

function loadRoom(id: string) {
  roomId = id
  roster = null
  teams = null
  get('/api/match/v2/match/' + id).then(j => {
    const p = j && (j.payload || j)
    seen(id, p)
    const map = new Map<string, string>()
    const list: Team[] = []
    for (const key of ['faction1', 'faction2']) {
      const t = p && p.teams && p.teams[key]
      if (!t) continue
      const team: Team = { name: t.name || '', ids: [], nicks: [], elos: [] }
      for (const r of t.roster || []) {
        const pid = r.id || r.playerId
        if (!r.nickname || !pid) continue
        map.set(r.nickname, pid)
        team.ids.push(pid)
        team.nicks.push(r.nickname)
        if (Number(r.elo)) team.elos.push(Number(r.elo))
      }
      list.push(team)
    }
    if (!map.size) report('match roster fields changed')
    if (roomId !== id) return
    roster = map
    teams = list
    for (const pid of map.values()) {
      playerStats(pid)
      lifetime(pid)
    }
    decorate()
  }).catch(() => report('match request failed'))
}

function rowHtml(s: Stats | null, matches: number | null) {
  const none = '<b class="dim">–</b>'
  const col = (v: string, label: string) => `<div class="col">${v}<span>${label}</span></div>`
  return `<div class="cols num">
      ${col(matches ? `<b>${num(matches)}</b>` : none, tr('matches'))}
      ${col(s && s.n ? `<b>${s.rate}%</b>` : none, tr('wins'))}
      ${col(s && s.n && s.rating !== null ? `<b class="${s.rating >= 1.25 ? 'up' : ''}">${fix(s.rating, 2)}</b>` : none, tr('rating'))}
      ${col(s && s.n && s.swing !== null ? `<b class="${s.swing < 0 ? 'down' : ''}">${signedFix(s.swing, 2)}%</b>` : none, tr('swing'))}
      ${col(s && s.n && s.k !== null ? `<b>${Math.round(s.k)}/${Math.round(s.d!)}/${Math.round(s.a!)}</b>` : none, 'K/D/A')}
      ${col(s && s.n ? `<b>${fix(s.kd, 2)}</b>` : none, 'K/D')}
      ${col(s && s.n && s.adr !== null ? `<b>${fix(s.adr, 1)}</b>` : none, 'ADR')}
    </div>`
}

// a new account (young, or few CS2 matches on a not old one) with strong recent form
function smurfWhy(s: Stats | null, matches: number | null, made: number | null) {
  if (!s || s.n < 10) return null
  const strong = s.rating !== null ? s.rating >= 1.25 : s.kd >= 1.3
  const days = made ? Math.floor((Date.now() - made) / 86400000) : null
  const young = days !== null && days < 180
  const few = matches !== null && matches < 100 && (days === null || days < 730)
  if (!strong || !(young || few)) return null
  const why: string[] = []
  if (days !== null) why.push(tr('age', { n: num(days) }))
  if (matches !== null) why.push(tr('career', { n: num(matches) }))
  why.push(s.rating !== null ? tr('formrating', { r: fix(s.rating, 2), n: s.n }) : tr('formkd', { r: fix(s.kd, 2), n: s.n }))
  return why
}

function smurfFill(c: Card, why: string[]) {
  const slot = c.markRoot.querySelector<HTMLElement>('.smurf-slot')!
  slot.innerHTML = `<span class="smurf">${esc(tr('smurf'))}</span>`
  const pill = slot.firstElementChild as HTMLElement
  const html = `<h5>${esc(tr('smurftitle'))}</h5><h6>${esc(tr('smurfwhy'))}</h6><div class="why">${why.map(w => `<div>${esc(w)}</div>`).join('')}</div>`
  pill.addEventListener('mouseenter', () => showTip(c.markRoot, pill, html, 'tip'))
  pill.addEventListener('mouseleave', () => {
    const tip = c.markRoot.querySelector('.tip')
    if (tip) tip.remove()
  })
}

// the session can arrive after the cards were filled, so this runs on every decorate
function addMeetings(c: Card) {
  const me = st.data
  if (!c.pid || !me || !me.id || me.id === c.pid || c.metFor === me.id) return
  c.metFor = me.id
  const pid = c.pid, room = roomId
  history(me.id).then(rows => {
    if (c.row.isConnected) metFill(c, met(rows, pid, room))
  })
}

function fillCard(c: Card) {
  if (c.filled || !roster) return
  const pid = roster.get(c.nick)
  if (!pid) {
    c.flag.remove()
    c.row.remove()
    c.filled = true
    return
  }
  c.filled = true
  countryOf(pid).then(code => {
    if (!code) return c.flag.remove()
    c.flagRoot.querySelector('.slot')!.innerHTML = flagImg(code, 'country')
    hydrate(c.flagRoot)
  })
  showStats(c, pid)
  c.pid = pid
  addMeetings(c)
}

function showStats(c: Card, pid: string) {
  Promise.all([playerStats(pid), lifetime(pid)]).then(([s, n]) => {
    c.rowRoot.querySelector('.slot')!.innerHTML = rowHtml(s, n)
    c.rowRoot.querySelector('.cap')!.textContent = s && s.n ? tr('last', { n: s.n }) : ''
    if (s && s.run >= 2) c.markRoot.querySelector('.streak-slot')!.innerHTML = streak(s.run, s.win)
    return profileOf(pid).then(p => {
      const why = smurfWhy(s, n, p.t)
      if (why && c.row.isConnected) smurfFill(c, why)
    })
  })
}

function refill(pid: string) {
  for (const c of cards) if (c.pid === pid && c.row.isConnected) showStats(c, pid)
  if (teams) teams.forEach((t, i) => { if (t.root && t.ids.includes(pid)) showTeam(t, i) })
}

function tight(on: boolean) {
  document.documentElement.classList.toggle('cs2v-room', on)
  if (on && !document.getElementById('cs2v-room-css') && document.head) {
    const css = document.createElement('style')
    css.id = 'cs2v-room-css'
    css.textContent = ROOM_LAYOUT
    document.head.appendChild(css)
  }
}

function teamHtml(t: Team, list: { s: Stats | null; n: number | null }[], right: boolean) {
  const ok = list.filter(x => x.s && x.s.n) as { s: Stats; n: number | null }[]
  const mean = (f: (x: { s: Stats }) => number | null) => {
    const v = ok.map(f).filter((x): x is number => x !== null && !isNaN(x))
    return v.length ? v.reduce((a, b) => a + b, 0) / v.length : null
  }
  const elo = t.elos.length ? Math.round(t.elos.reduce((a, b) => a + b, 0) / t.elos.length) : null
  const counted = list.filter(x => x.n)
  const matches = counted.length ? counted.reduce((a, x) => a + x.n!, 0) : null
  const games = ok.reduce((a, x) => a + x.s.n, 0)
  const rate = games ? Math.floor(ok.reduce((a, x) => a + x.s.wins, 0) / games * 100) : null
  const rating = mean(x => x.s.rating), swing = mean(x => x.s.swing), kd = mean(x => x.s.kd), adr = mean(x => x.s.adr)
  const col = (v: string | null, label: string) => `<div class="col"><b class="${v === null ? 'dim' : ''}">${v === null ? '–' : v}</b><span>${label}</span></div>`
  return `<div class="team ${right ? 'end' : ''}">
      <div class="sum num">${elo ? `${skill(band(elo)[0], 20)}<b>${num(elo)}</b>` : ''}${elo && matches ? '<i></i>' : ''}${matches ? `<b>${num(matches)}</b> ${tr('matches')}` : ''}</div>
      <div class="cols num">
        ${col(rate === null ? null : rate + '%', tr('wins'))}
        ${col(rating === null ? null : `<span class="${rating >= 1.25 ? 'up' : ''}">${fix(rating, 2)}</span>`, tr('rating'))}
        ${col(swing === null ? null : `<span class="${swing < 0 ? 'down' : ''}">${signedFix(swing, 2)}%</span>`, tr('swing'))}
        ${col(kd === null ? null : fix(kd, 2), 'K/D')}
        ${col(adr === null ? null : fix(adr, 1), 'ADR')}
      </div></div>`
}

function decorateTeams() {
  if (!teams) return
  const infos = [...document.querySelectorAll(SEL.faction)]
  teams.forEach((t, i) => {
    if (t.host && t.host.isConnected) return
    const info = infos.find(el => (el.textContent || '').includes(t.name))
    if (!info) return
    const host = t.host = document.createElement('div')
    const root = t.root = host.attachShadow({ mode: 'closed' })
    root.innerHTML = `<style>${ROOM_CSS}</style><div class="slot"></div>`
    ;(info.querySelector(SEL.factionDetails) || info).appendChild(host)
    showTeam(t, i)
  })
}

function showTeam(t: Team, i: number) {
  Promise.all(t.ids.map(id => Promise.all([playerStats(id), lifetime(id)]).then(([s, n]) => ({ s, n })))).then(list => {
    if (t.root) t.root.querySelector('.slot')!.innerHTML = teamHtml(t, list, i === 0)
  })
}

const KNOWN_MAPS = new Set(['ancient', 'anubis', 'dust2', 'inferno', 'mirage', 'nuke', 'overpass', 'train', 'vertigo', 'cache', 'office', 'italy'])
const mapBoxes = new WeakMap<Element, MapBox>()
type Pools = { teams: Record<string, [number, number]>[]; players: { nick: string; maps: Record<string, [number, number]> }[][] }
let teamMaps: Promise<Pools> | null = null, teamMapsFor = ''

// pooled wins and matches per map for each team: every recent 5v5 match of every player counts once
function poolMaps() {
  if (teamMaps && teamMapsFor === roomId) return teamMaps
  teamMapsFor = roomId
  const list = teams || []
  teamMaps = Promise.all(list.map(t => Promise.all(t.ids.map(playerStats)))).then(all => {
    const players = all.map((stats, i) => stats.map((st, j) => ({ nick: list[i].nicks[j] || '', maps: (st && st.maps) || {} })))
    const pooled = players.map(team => {
      const out: Record<string, [number, number]> = {}
      for (const p of team)
        for (const [k, [w, n]] of Object.entries(p.maps)) {
          const sum = out[k] || (out[k] = [0, 0])
          sum[0] += w
          sum[1] += n
        }
      return out
    })
    return { teams: pooled, players }
  })
  return teamMaps
}

const rate = (t: [number, number] | undefined, min: number) => t && t[1] >= min ? Math.round(t[0] / t[1] * 100) : null

function mapHtml(pools: Pools, key: string) {
  const rates = pools.teams.map(p => rate(p[key], 3))
  // a lead of 5 points or more is marked
  const lead = rates[0] !== null && rates[1] !== null && Math.abs(rates[0] - rates[1]) >= 5 ? (rates[0] > rates[1] ? 0 : 1) : -1
  const col = (i: number) => {
    const r = rates[i], n = pools.teams[i][key] ? pools.teams[i][key][1] : 0
    return `<div class="col ${i ? 'r' : 'l'}"><b class="${lead === i ? 'edge' : ''}">${r === null ? '–' : r + '%'}</b><span>${num(n)} ${tr('matches')}</span></div>`
  }
  return `<span class="mp num">${col(0)}${col(1)}</span>`
}

function mapTip(pools: Pools, key: string, title: string) {
  const team = (i: number) => {
    const rows = pools.players[i].map(p => ({ nick: p.nick, t: p.maps[key] || [0, 0] as [number, number] })).sort((a, b) => b.t[1] - a.t[1])
    return `<div class="pc num"><span class="tn">${esc((teams && teams[i] && teams[i].name) || '')}</span>${rows.map(r => r.t[1]
      ? `<span>${esc(r.nick)}</span><b>${r.t[0]} - ${r.t[1] - r.t[0]}</b><b>${rate(r.t, 1)}%</b>`
      : `<span class="none">${esc(r.nick)}</span><b class="none">–</b><b class="none"></b>`).join('')}</div>`
  }
  return `<h5>${esc(title)}</h5><h6>${tr('last', { n: 30 })}</h6><div class="pt">${team(0)}${team(1)}</div>`
}

function showTip(root: ShadowRoot, at: HTMLElement, html: string, cls = 'tip wide') {
  let tip = root.querySelector<HTMLElement>('.tip')
  if (!tip) {
    tip = document.createElement('div')
    tip.style.pointerEvents = 'none'
    root.appendChild(tip)
  }
  tip.className = cls
  tip.innerHTML = html
  const r = at.getBoundingClientRect()
  const below = r.bottom + 8 + tip.offsetHeight < innerHeight
  const top = below ? r.bottom + 8 : Math.max(8, r.top - 8 - tip.offsetHeight)
  const left = Math.max(8, Math.min(innerWidth - tip.offsetWidth - 8, r.left + r.width / 2 - tip.offsetWidth / 2))
  tip.style.top = top + 'px'
  tip.style.left = left + 'px'
  // a transformed FACEIT ancestor moves position:fixed, so correct by what was measured
  const got = tip.getBoundingClientRect()
  tip.style.top = 2 * top - got.top + 'px'
  tip.style.left = 2 * left - got.left + 'px'
}

// team win rates on the map cards (the veto list and the picked map): left team on the left, right team on the right
function decorateMaps() {
  if (!teams || teams.length !== 2) return
  for (const card of document.querySelectorAll<HTMLElement>(SEL.mapCard)) {
    const name = card.querySelector(SEL.mapName) || card
    const title = (name.textContent || '').trim().split(/\s+/)[0]
    const key = mapKey(title)
    if (!KNOWN_MAPS.has(key)) continue
    const end = card.querySelector<HTMLElement>('.endSlot') || card.querySelector<HTMLElement>(SEL.mapEnd)
    const pad = Math.round(end ? card.getBoundingClientRect().right - end.getBoundingClientRect().left + 4 : 12) + 'px'
    let box = mapBoxes.get(card)
    if (!box || !box.host.isConnected || box.key !== key) {
      if (box) box.host.remove()
      card.setAttribute('data-cs2v-map', '')
      const host = document.createElement('span')
      host.style.cssText = 'position:absolute;inset:0;display:flex;align-items:center;padding-left:12px;pointer-events:none;z-index:5'
      const root = host.attachShadow({ mode: 'closed' })
      root.innerHTML = `<style>${ROOM_CSS}</style><span class="slot mp"></span>`
      if (getComputedStyle(card).position === 'static') card.style.position = 'relative'
      card.appendChild(host)
      const mine: MapBox = box = { host, root, key, card }
      mapBoxes.set(card, mine)
      poolMaps().then(pools => {
        if (!mine.host.isConnected) return
        const slot = mine.root.querySelector<HTMLElement>('.slot')!
        slot.innerHTML = mapHtml(pools, key)
        for (const col of slot.querySelectorAll<HTMLElement>('.col')) {
          col.addEventListener('mouseenter', () => {
            // above the overlays of the cards below
            mine.host.style.zIndex = '50'
            showTip(mine.root, slot, mapTip(pools, key, title))
          })
          col.addEventListener('mouseleave', () => {
            mine.host.style.zIndex = '5'
            const tip = mine.root.querySelector('.tip')
            if (tip) tip.remove()
          })
        }
      })
    }
    if (box.host.style.paddingRight !== pad) box.host.style.paddingRight = pad
  }
  hintMaps()
}

// a banned map card fades out; only the maps still in the veto count
const inVeto = (b: MapBox) => {
  if (!b.card.isConnected) return false
  const css = getComputedStyle(b.card)
  return Number(css.opacity) > .6 && !css.filter.includes('grayscale')
}

// during the veto: the map the other team is strongest on gets Ban, the one my team is strongest on gets Keep
function hintMaps() {
  const me = st.data, list = teams
  const boxes = [...document.querySelectorAll<HTMLElement>('[data-cs2v-map]')].map(c => mapBoxes.get(c)).filter((b): b is MapBox => !!b && b.host.isConnected)
  const mineAt = me && list ? list.findIndex(t => t.ids.includes(me.id)) : -1
  const set = (b: MapBox, h: string) => {
    if (b.hint === h) return
    b.hint = h
    if (!h) {
      if (b.tag) b.tag.remove()
      return
    }
    if (!b.tag) {
      b.tag = document.createElement('span')
      // outside the flow, the map name stays centered
      b.tag.style.cssText = 'position:absolute;top:50%;transform:translateY(-50%);white-space:nowrap;pointer-events:none;z-index:6'
      b.tagRoot = b.tag.attachShadow({ mode: 'closed' })
    }
    b.tagRoot!.innerHTML = `<style>${ROOM_CSS}</style><span class="hint-tag ${h}">${tr(h as 'ban' | 'keep')}</span>`
    if (b.tag.parentElement !== b.card) b.card.appendChild(b.tag)
    place(b)
  }
  // right after the map name; the name box clips, so the tag sits on the card
  const place = (b: MapBox) => {
    const middle = b.card.querySelector('[class*="MiddleSlotWrapper"]')
    if (!b.tag || !b.tag.isConnected || !middle) return
    const left = Math.round(middle.getBoundingClientRect().right - b.card.getBoundingClientRect().left + 8) + 'px'
    if (b.tag.style.left !== left) b.tag.style.left = left
  }
  for (const b of boxes) place(b)
  // one map left is the picked map, not a veto
  const live = boxes.filter(inVeto)
  if (mineAt < 0 || live.length < 3) {
    for (const b of boxes) set(b, '')
    return
  }
  poolMaps().then(pools => {
    const theirs = 1 - mineAt
    let ban: MapBox | null = null, keep: MapBox | null = null, lo = -5, hi = 5
    for (const b of live) {
      const us = rate(pools.teams[mineAt][b.key], 3), them = rate(pools.teams[theirs][b.key], 3)
      if (us === null || them === null) continue
      const d = us - them
      if (d <= lo) { lo = d; ban = b }
      if (d >= hi) { hi = d; keep = b }
    }
    for (const b of boxes) set(b, b === ban ? 'ban' : b === keep ? 'keep' : '')
  })
}

export function initRoom() {
  // a ban can change only a card's style, which the page observer does not see
  setInterval(() => { if (roomId) hintMaps() }, 1500)
  try {
    window.chrome.webview.addEventListener('message', (e: MessageEvent) => {
      const d = e.data
      if (typeof d !== 'string' || !d.startsWith('cs2v-state:')) return
      const [id, s] = d.slice(11).split(':')
      if (id) onDemoState(id, s)
    })
  } catch {}
}

export function decorate() {
  const m = location.pathname.match(ROOM)
  if (document.documentElement) tight(!!m)
  if (!m) {
    roomId = ''
    cards = []
    return
  }
  if (m[1] !== roomId) loadRoom(m[1])
  cards = cards.filter(c => c.row.isConnected)
  for (const body of document.querySelectorAll(SEL.player)) {
    const had = decorated.get(body)
    if (had && had.row.isConnected) continue
    const nick = body.querySelector(SEL.nick)
    const names = body.querySelector(SEL.names)
    const end = body.querySelector(SEL.endSlot)
    const card = body.closest<HTMLElement>(SEL.card)
    if (!nick || !names || !end || !card) continue
    const who = names.querySelector(SEL.nickBox) || names
    const flag = document.createElement('span')
    const flagRoot = flag.attachShadow({ mode: 'closed' })
    flagRoot.innerHTML = `<style>${ROOM_CSS}</style><span class="slot"></span>`
    flag.style.cssText = 'display:inline-flex;align-items:center;flex:none;width:16px;height:11px'
    who.insertBefore(flag, who.firstChild)
    const mark = document.createElement('span')
    const markRoot = mark.attachShadow({ mode: 'closed' })
    markRoot.innerHTML = `<style>${ROOM_CSS}</style><span class="marks"><span class="smurf-slot"></span><span class="streak-slot"></span></span>`
    mark.style.cssText = 'display:inline-flex;align-items:center'
    end.insertBefore(mark, end.firstChild)
    const row = document.createElement('div')
    const rowRoot = row.attachShadow({ mode: 'closed' })
    rowRoot.innerHTML = `<style>${ROOM_CSS}</style><div class="row"><div class="capline"><span class="cap"></span><span class="met-slot"></span></div><div class="slot">${rowHtml(null, null)}</div></div>`
    card.after(row)
    card.style.borderBottomLeftRadius = '0'
    card.style.borderBottomRightRadius = '0'
    const c: Card = { nick: (nick.textContent || '').trim(), row, rowRoot, markRoot, flag, flagRoot, filled: false }
    decorated.set(body, c)
    cards.push(c)
  }
  for (const c of cards) {
    fillCard(c)
    addMeetings(c)
  }
  decorateTeams()
  decorateMaps()
}
