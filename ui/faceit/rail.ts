import { FIELDS, SEL } from './contract'
import { flagImg, hydrate } from './flags'
import { BANDS, CLOSE, band, skill, streak, trend } from './icons'
import { take } from './me'
import { get } from './net'
import { report } from './report'
import { st } from './state'
import { LANG, LOCALE, esc, mapName, num, tr } from './text'

type Match = { id: string; map: string; win: boolean; own: number | null; other: number | null; elo: number; delta: number; date: number }
type More = { matches: Match[]; played: number; won: number; rankRegion: number | null; rankCountry: number | null }

const CSS = `
    :host { all: initial; position: relative; display: flex; justify-content: center; width: 100%;
      font-family: var(--f-font-family, var(--font-geist, Geist, system-ui, sans-serif)); color: var(--f-white-full, #f1f1f1); }
    * { box-sizing: border-box; }
    .skill { display: block; flex: none; }
    .tile { display: flex; flex-direction: column; align-items: center; gap: 4px; padding: 4px 2px; border: 0; border-radius: 4px;
      background: transparent; color: inherit; font: inherit; cursor: pointer; }
    .tile:focus-visible, .x:focus-visible, .m:focus-visible { outline: var(--f-focus-visible-outline, 1px solid #ff4b00); outline-offset: 0; }
    .mark { position: absolute; left: 0; top: 50%; width: 4px; height: 25px; margin-top: -12.5px; border-radius: 0 8px 8px 0;
      background: var(--f-white-full, #f1f1f1); display: none; }
    .tile[aria-expanded="true"] ~ .mark { display: block; }
    .elo { font-size: var(--f-font-size-xxs, 12px); font-weight: 700; line-height: 12px; letter-spacing: .24px; font-variant-numeric: tabular-nums; }

    .panel { position: fixed; z-index: 2147483000; width: 288px; display: flex; flex-direction: column; overflow: hidden;
      background: var(--f-surface-level-1, #121212); border: 1px solid var(--f-surface-level-3, #242424); border-radius: 8px;
      box-shadow: var(--f-shadow-l, 0 4px 16px 4px rgba(6, 6, 6, .6));
      font-size: var(--f-font-size-xs, 14px); line-height: var(--f-line-height-xs, 20px); letter-spacing: .28px; }
    .top { display: flex; align-items: center; justify-content: space-between; height: 64px; padding: var(--f-space-m, 16px); flex: none;
      box-shadow: var(--f-surface-level-3, #242424) 0 -1px 0 0 inset; }
    h5 { margin: 0; font-size: var(--f-font-size-m, 22px); font-weight: 700; line-height: var(--f-line-height-m, 28px); letter-spacing: .11px; }
    .x { display: flex; padding: 4px; border: 0; border-radius: 4px; background: transparent; color: var(--f-white-medium, #a7a7a7); cursor: pointer; }
    .x:hover { color: var(--f-white-full, #f1f1f1); }
    .body { flex: 0 1 auto; min-height: 0; overflow: auto; padding: 16px 4px 8px; display: flex; flex-direction: column; gap: 8px; scrollbar-gutter: stable; }
    .body::-webkit-scrollbar { width: var(--f-scrollbar-width, 4px); height: var(--f-scrollbar-height, 4px); }
    .body::-webkit-scrollbar-thumb { background-color: var(--f-surface-level-4, #2e2e2e); border-radius: 2px; }
    .in { margin: 0 12px; }
    .label { margin: 0 12px; font-size: var(--f-font-size-xxs, 12px); line-height: var(--f-line-height-xxs, 16px); letter-spacing: .24px; color: var(--f-white-medium, #a7a7a7); }
    .rule { height: 1px; margin: 8px 12px; flex: none; background: var(--f-surface-level-3, #242424); }
    .dim { color: var(--f-white-medium, #a7a7a7); }
    .num { font-variant-numeric: tabular-nums; }
    .up { color: var(--f-common-outcome-win, #05ff00); } .down { color: var(--f-common-outcome-loss, #ef0000); }

    .head { display: flex; align-items: center; gap: 12px; }
    .big { display: flex; align-items: center; gap: 8px; font-size: var(--f-font-size-m, 22px); font-weight: 700; line-height: var(--f-line-height-m, 28px); letter-spacing: .11px; }
    .big .trend { font-size: var(--f-font-size-xs, 14px); line-height: var(--f-line-height-xs, 20px); letter-spacing: .28px; font-weight: 400; }
    .head .streak { margin-left: auto; align-self: flex-start; margin-top: 6px; }
    .streak { position: relative; display: inline-block; width: 20px; height: 20px; }
    .streak svg { display: block; }
    .streak i { position: absolute; right: 0; font-style: normal; font-size: 10px; line-height: 11.6px; font-variant-numeric: tabular-nums; }
    .streak.up i { top: -6px; } .streak.down i { bottom: -6px; }
    .trend { display: inline-flex; align-items: center; gap: 4px; font-variant-numeric: tabular-nums; }
    .bar { height: 10px; margin-top: 16px; background: var(--f-core-primary-medium, rgba(255, 75, 0, .16)); }
    .bar i { display: block; height: 100%; background: var(--f-core-primary-enabled, #ff4b00); }
    .ends { display: flex; justify-content: space-between; gap: 8px; margin-top: 2px; font-size: var(--f-font-size-xxxs, 10px); line-height: var(--f-line-height-xxs, 16px); letter-spacing: .2px; }
    .stats { display: flex; align-items: center; gap: 8px; flex-wrap: wrap; }
    .stats b, .wl b, .rank b { font-weight: 700; }
    .wl { display: flex; align-items: center; justify-content: space-between; gap: 8px; }
    .wl span { display: inline-flex; align-items: center; gap: 4px; }
    .res { display: inline-flex; align-items: center; justify-content: center; width: 20px; height: 20px; flex: none; border-radius: 4px;
      font-size: var(--f-font-size-xxs, 12px); font-weight: 700; line-height: 12px; letter-spacing: 0; color: var(--f-black-full, #060606); }
    .res.w { background: var(--f-common-outcome-win, #05ff00); } .res.l { background: var(--f-common-outcome-loss, #ef0000); }

    .m { position: relative; display: grid; grid-template-columns: 20px 1fr auto; align-items: center; gap: 8px; margin: 0 4px; padding: 8px 12px 8px 16px;
      border-radius: 4px; background: var(--f-interaction-enabled, rgba(241, 241, 241, .05)); color: inherit; text-decoration: none;
      transition: background-color var(--f-duration-fast, .15s); }
    .m:hover { background: var(--f-interaction-focused, rgba(241, 241, 241, .08)); }
    .m::before { content: ""; position: absolute; left: 0; top: 0; bottom: 0; width: 4px; border-radius: 4px 0 0 4px; }
    .m.w::before { background: var(--f-common-outcome-win, #05ff00); } .m.l::before { background: var(--f-common-outcome-loss, #ef0000); }
    .score b { font-weight: 700; }
    .m.w .score b { color: var(--f-common-outcome-win, #05ff00); } .m.l .score b { color: var(--f-common-outcome-loss, #ef0000); }
    .sub { display: block; font-size: var(--f-font-size-xxs, 12px); line-height: var(--f-line-height-xxs, 16px); letter-spacing: .24px; color: var(--f-white-medium, #a7a7a7); }
    .after { display: flex; flex-direction: column; align-items: flex-end; }
    .wait { height: 52px; margin: 0 4px; border-radius: 4px; background: var(--f-interaction-enabled, rgba(241, 241, 241, .05)); }

    .rank { display: flex; align-items: center; justify-content: space-between; height: 24px; }
    .rank > span { display: inline-flex; align-items: center; gap: 8px; }
    .flag { display: block; width: 24px; height: 16px; border-radius: 2px; }
    .foot { margin: 8px 12px 0; font-size: var(--f-font-size-xxxs, 10px); line-height: var(--f-line-height-xxs, 16px); letter-spacing: .2px; color: var(--f-white-low, #5d5d5d); }
  `

let more: More | null = null, loading = false, found = ''
let host: HTMLDivElement | null = null, root: ShadowRoot | null = null, tile: HTMLButtonElement | null = null, panel: HTMLDivElement | null = null

async function refresh() {
  if (loading) return
  loading = true
  try {
    const me = await get('/api/users/v1/sessions/me').catch(() => null)
    if (me) take(me)
    if (!st.data) {
      const id = localStorage.getItem('cs2v.test.id')
      if (id) take({ ...(await get('/api/users/v1/users/' + id)).payload, id })
    }
  } catch {
  } finally {
    loading = false
  }
}

async function details() {
  if (!st.data || Date.now() - st.moreAt < 120000) return
  st.moreAt = Date.now()
  const d = st.data
  const [hist, life, region, country] = await Promise.all([
    get(`/api/stats/v1/stats/time/users/${d.id}/games/cs2?page=0&size=40`).catch(() => []),
    get(`/api/stats/v1/stats/users/${d.id}/games/cs2`).catch(() => null),
    get(`/api/ranking/v1/globalranking/cs2/${d.region}/${d.id}`).catch(() => null),
    d.country ? get(`/api/ranking/v1/globalranking/cs2/${d.region}/${d.id}?country=${d.country.toLowerCase()}`).catch(() => null) : null,
  ])
  if (!Array.isArray(hist)) report('history request failed')
  else if (hist.length && !FIELDS.history.every(k => k in hist[0])) report('history fields changed')
  const list: any[] = (Array.isArray(hist) ? hist : []).filter((m: any) => m.elo).slice(0, 30)
  const lt = life && life.lifetime
  if (!lt) report('lifetime request failed')
  else if (!FIELDS.lifetime.every(k => k in lt)) report('lifetime fields changed')
  if (!region || typeof region.payload !== 'number') report('ranking request failed')
  more = {
    matches: list.map(m => {
      const s = String(m.i18 || '').split('/').map(x => Number(x.trim()))
      const win = m.i10 === '1'
      const own = s.length === 2 ? (win ? Math.max(...s) : Math.min(...s)) : null
      return { id: m.matchId, map: mapName(m.i1), win, own, other: own === null ? null : s[0] + s[1] - own, elo: Number(m.elo), delta: Number(m.elo_delta), date: Number(m.date) }
    }),
    played: lt ? Number(lt.m1) : 0,
    won: lt ? Number(lt.m2) : 0,
    rankRegion: region && region.payload,
    rankCountry: country && country.payload,
  }
  if (panel) fill()
}

function bodyHtml() {
  const d = st.data!, b = band(d.elo), next = BANDS[b[0]]
  const progress = b[0] === 10 ? 1 : (d.elo - b[1]) / (b[2] + 1 - b[1])
  const m = more ? more.matches : null
  let run = 0
  while (m && run < m.length && m[run].win === m[0].win) run++
  let html = `
      <div class="in head">${skill(d.level, 48)}
        <div><div class="big num">${num(d.elo)}${m && m.length ? trend(m[0].delta) : ''}</div><div class="dim">${tr('level', { n: d.level })}</div></div>
        ${run ? streak(run, m![0].win) : ''}</div>
      <div class="in"><div class="bar"><i style="width:${(Math.max(0, Math.min(1, progress)) * 100).toFixed(1)}%"></i></div>
        <div class="ends dim num"><span>${num(b[1])}</span><span>${next ? tr('next', { n: num(b[2] + 1 - d.elo), m: next[0] }) : tr('top')}</span><span>${next ? num(b[2]) : ''}</span></div></div>`
  if (more && more.played)
    html += `<div class="in stats num"><span><b>${num(more.played)}</b> <span class="dim">${tr('matches')}</span></span><span class="dim">•</span>
        <span><b>${(more.won / more.played * 100).toLocaleString(LOCALE, { minimumFractionDigits: 1, maximumFractionDigits: 1 })}%</b> <span class="dim">${tr('winrate')}</span></span></div>`
  html += '<div class="rule"></div>'
  if (m && m.length) {
    const w = m.filter(x => x.win).length
    const change = m[0].elo - m[m.length - 1].elo
    html += `<div class="label">${tr('last', { n: m.length })}</div>
        <div class="in wl num"><span><span class="dim">${tr('change')}</span><b>${change > 0 ? '+' : change < 0 ? '−' : ''}${num(Math.abs(change))}</b></span>
          <span><span class="res w">W</span><b class="up">${w}</b><span class="dim">/</span><span class="res l">L</span><b class="down">${m.length - w}</b></span></div>
        <div class="rule"></div>`
  }
  html += `<div class="label">${tr('recent')}</div>`
  if (!more) html += '<div class="wait"></div>'.repeat(5)
  else for (const x of m!.slice(0, 5)) {
    const when = new Date(x.date).toLocaleDateString(LOCALE, { weekday: 'short', day: 'numeric', month: 'short' })
    html += `<a class="m ${x.win ? 'w' : 'l'}" href="/${LANG}/cs2/room/${esc(x.id)}/scoreboard" target="_top">
        <span class="res ${x.win ? 'w' : 'l'}">${x.win ? 'W' : 'L'}</span>
        <span><span class="score num">${x.own === null ? '' : `<b>${x.own}</b> : ${x.other}`}</span><span class="sub">${esc(x.map)} · ${esc(when)}</span></span>
        <span class="after num"><span>${num(x.elo)}</span>${trend(x.delta)}</span></a>`
  }
  if (more && more.rankRegion)
    html += `<div class="rule"></div><div class="label">${tr('ranking')}</div>
        <div class="in rank num"><span>${flagImg(d.region, 'region')}<span class="dim">${esc(d.region)}</span></span><b>#${num(more.rankRegion)}</b></div>
        ${more.rankCountry ? `<div class="in rank num"><span>${flagImg(d.country, 'country')}<span class="dim">${esc(d.country)}</span></span><b>#${num(more.rankCountry)}</b></div>` : ''}`
  return html + '<div class="foot">cs2voice</div>'
}

function fill() {
  const body = panel!.querySelector<HTMLElement>('.body')!, top = body.scrollTop
  body.innerHTML = bodyHtml()
  hydrate(body)
  body.scrollTop = top
}

function render() {
  if (!tile) return
  const d = st.data
  host!.style.display = d ? '' : 'none'
  if (!d) return
  tile.innerHTML = `${skill(d.level, 32)}<span class="elo">${num(d.elo)}</span>`
  tile.setAttribute('aria-label', `Elo ${num(d.elo)}, ${tr('level', { n: d.level })}`)
  if (panel) fill()
}

function place() {
  if (!panel) return
  const c = document.querySelector(SEL.canvas)
  if (!c) report('canvas not found, panel placed from the rail')
  const r = c ? c.getBoundingClientRect() : { top: 8, right: tile!.getBoundingClientRect().left - 8, bottom: innerHeight - 8 }
  panel.style.top = (r.top + 9) + 'px'
  panel.style.right = (innerWidth - r.right + 9) + 'px'
  panel.style.maxHeight = (r.bottom - r.top - 18) + 'px'
}

function closeTheirs() {
  for (const p of document.querySelectorAll(SEL.theirPanel)) {
    const r = p.getBoundingClientRect()
    if (getComputedStyle(p).position !== 'fixed' || r.height < innerHeight * 0.5 || r.right < innerWidth - 120) continue
    const x = [...p.querySelectorAll('button')].find(b => b.querySelector(SEL.theirClose))
    if (x) x.click()
    else report('close button of their panel not found')
  }
}

function show() {
  if (!st.data) return
  closeTheirs()
  panel = document.createElement('div')
  panel.className = 'panel'
  panel.setAttribute('role', 'dialog')
  panel.setAttribute('aria-label', 'Elo')
  panel.innerHTML = `<div class="top"><h5>Elo</h5><button class="x" type="button" aria-label="${tr('close')}">${CLOSE}</button></div><div class="body"></div>`
  panel.querySelector('.x')!.addEventListener('click', () => hide())
  root!.appendChild(panel)
  place()
  fill()
  tile!.setAttribute('aria-expanded', 'true')
  details()
}

function hide(focus?: boolean) {
  if (!panel) return
  panel.remove()
  panel = null
  tile!.setAttribute('aria-expanded', 'false')
  if (focus) tile!.focus()
}

function anchor() {
  const right = (el: Element) => el.getBoundingClientRect().left > innerWidth - 110
  for (const item of document.querySelectorAll(SEL.railItem))
    if (item.querySelector('img') && right(item) && item.parentElement && item.parentElement.children.length > 1) {
      found = 'class'
      return item
    }
  for (const img of document.querySelectorAll('img')) {
    const r = img.getBoundingClientRect()
    if (r.width < 24 || r.width > 64 || !right(img) || r.top > 160) continue
    let item: Element = img
    while (item.parentElement && item.parentElement.children.length < 3) item = item.parentElement
    found = 'position'
    return item.parentElement ? item : null
  }
  return null
}

export function mount() {
  const at = anchor()
  if (!at || (host && host.isConnected && host.previousElementSibling === at)) return
  if (!host) {
    host = document.createElement('div')
    root = host.attachShadow({ mode: 'closed' })
    root.innerHTML = `<style>${CSS}</style><button class="tile" type="button" aria-haspopup="dialog" aria-expanded="false"></button><span class="mark"></span>`
    tile = root.querySelector<HTMLButtonElement>('.tile')!
    for (const type of ['pointerdown', 'mousedown', 'mouseup', 'click'])
      host.addEventListener(type, e => e.stopPropagation())
    tile.addEventListener('click', e => {
      e.preventDefault()
      panel ? hide() : show()
    })
    setTimeout(async () => {
      if (st.data) return
      await refresh()
      if (st.data) report('session response not caught, used own request')
    }, 3000)
  }
  hide()
  at.after(host)
  performance.mark('cs2v-mount')
  render()
}

export function changed() {
  setTimeout(() => {
    if (!host || !host.isConnected) report('rail item not found')
    else if (found === 'position') report('rail found by position, avatar class changed')
  }, 10000)
  render()
}

// FACEIT updates Elo some time after a match ends, so ask again until the number changes
export function afterMatch() {
  const was = st.data && st.data.elo
  for (const ms of [20000, 60000, 150000])
    setTimeout(() => { if (st.data && st.data.elo === was) refresh() }, ms)
}

export function initRail() {
  document.addEventListener('click', e => { if (panel && !e.composedPath().includes(host!)) hide() }, true)
  document.addEventListener('keydown', e => { if (e.key === 'Escape' && panel) hide(true) })
  addEventListener('resize', place)
  addEventListener('focus', () => { if (Date.now() - st.seen > 300000) refresh() })
}
