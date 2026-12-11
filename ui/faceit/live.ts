import { ROOM, SEL, WATCH_HASH } from './contract'
import { get } from './net'
import { post, report } from './report'
import { st } from './state'
import { tr } from './text'

type Live = { id: string; state: string; map: string; ip: string; port: number }

const DONE = /^(FINISHED|CANCELLED|ABORTED)$/
const MATCH_ID = /\b1-[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\b/
const SOCKET_HINT = /check_?in|match_?found|matchfound|match_state|"state"\s*:\s*"(VOTING|CONFIGURING|READY|ONGOING)"/i
const IDLE_POLL_MS = 20000

const LOGO = `<svg viewBox="0 0 32 32" width="18" height="18" aria-hidden="true">
  <rect x="1.2" y="9.1" width="4.5" height="13.8" rx="2.25" fill="#d9a441"/><rect x="7.6" y="4.9" width="4.5" height="22.2" rx="2.25" fill="#d9a441"/>
  <rect x="13.75" y="1" width="4.5" height="30" rx="2.25" fill="#7cc48b"/><rect x="19.9" y="4.9" width="4.5" height="22.2" rx="2.25" fill="#6e9fd6"/>
  <rect x="26.3" y="9.1" width="4.5" height="13.8" rx="2.25" fill="#6e9fd6"/></svg>`

const BTN_CSS = `
  :host { all: initial; display: block; font-family: var(--f-font-family, var(--font-geist, Geist, system-ui, sans-serif)); }
  button { display: flex; align-items: center; justify-content: center; gap: 8px; width: 100%; height: 40px; padding: 0 16px;
    border: 1px solid var(--f-surface-level-3, #303030); border-radius: 4px; background: var(--f-surface-level-1, #161616);
    color: var(--f-white-full, #f1f1f1); font: inherit; font-size: 14px; font-weight: 700; letter-spacing: .28px; cursor: pointer; }
  button:hover { background: var(--f-surface-level-2, #1f1f1f); }
  button:disabled { cursor: default; opacity: .7; }
  svg { flex: none; }
`

let live: Live | null = null
let timer = 0
let last = ''
let found = false
let byState = false
let looking = false
let idleTimer = 0
let hinted = 0
const opening = new Map<string, string>()

function sendLive() {
  const msg = JSON.stringify(live && !DONE.test(live.state) ? live : { id: '' })
  if (msg === last) return
  last = msg
  post('cs2v-match:' + msg)
}

function autoCopy(l: Live) {
  if (!l.ip || !l.port) return
  const key = 'cs2v.ip.' + l.id
  try {
    if (sessionStorage.getItem(key)) return
    sessionStorage.setItem(key, '1')
  } catch {}
  post(`cs2v-copy:${l.ip}:${l.port}`)
}

function read(id: string, p: any): Live {
  const pick = p && p.voting && p.voting.map && p.voting.map.pick
  const srv = (p && p.clientCustom && p.clientCustom.server) || {}
  return {
    id,
    state: String((p && (p.state || p.status)) || ''),
    map: String((Array.isArray(pick) && pick[0]) || ''),
    ip: typeof srv.ip === 'string' ? srv.ip : '',
    port: Number(srv.port) || 0,
  }
}

function setFound(on: boolean) {
  if (on === found) return
  found = on
  post('cs2v-found:' + (on ? '1' : '0'))
}

export function seen(id: string, p: any) {
  const l = read(id, p)
  if (!l.state) return
  const checkIn = l.state === 'CHECK_IN'
  if (checkIn !== byState) {
    byState = checkIn
    setFound(checkIn)
  }
  if (DONE.test(l.state)) {
    if (live && live.id === id) {
      live = null
      clearTimeout(timer)
      sendLive()
    }
    return
  }
  const fresh = !live || live.id !== id
  live = l
  sendLive()
  autoCopy(l)
  if (fresh) {
    clearTimeout(timer)
    timer = setTimeout(poll, 5000)
  }
}

function poll() {
  const l = live
  if (!l) return
  get('/api/match/v2/match/' + l.id).then(j => {
    if (live && live.id === l.id) seen(l.id, j && (j.payload || j))
  }).catch(() => report('live match request failed')).finally(() => {
    if (!live || live.id !== l.id) return
    clearTimeout(timer)
    timer = setTimeout(poll, live.ip && live.state === 'ONGOING' ? 30000 : 5000)
  })
}

// Asks FACEIT for the player's active match. Runs on page changes, every IDLE_POLL_MS while
// there is no live match, and right away when a socket message mentions a match.
export function lookForMatch() {
  const me = st.id
  clearTimeout(idleTimer)
  idleTimer = setTimeout(lookForMatch, IDLE_POLL_MS)
  if (!me || looking || (live && !DONE.test(live.state))) return
  looking = true
  get('/api/match/v1/matches/groupByState?userId=' + me).then(j => {
    const groups = j && (j.payload || j)
    if (!groups || typeof groups !== 'object') return
    for (const [state, list] of Object.entries<any>(groups)) {
      if (DONE.test(state) || !Array.isArray(list)) continue
      for (const m of list) {
        const id = m && (m.id || m.matchId)
        if (typeof id === 'string' && id) {
          seen(id, { state, ...m })
          if (live && live.id === id) poll()
          return
        }
      }
    }
  }).catch(() => report('match state request failed')).finally(() => {
    looking = false
  })
}

function watchSocket() {
  const Native = window.WebSocket
  if (!Native) return
  const sniff = (data: unknown) => {
    if (typeof data !== 'string' || data.length > 200000) return
    if (!SOCKET_HINT.test(data) && !(MATCH_ID.test(data) && /match/i.test(data))) return
    const now = Date.now()
    if (now - hinted < 1500) return
    if (!hinted) report('match event from the socket')
    hinted = now
    setTimeout(lookForMatch, 300)
  }
  class Watched extends Native {
    constructor(url: string | URL, protocols?: string | string[]) {
      super(url, protocols)
      this.addEventListener('message', e => sniff((e as MessageEvent).data))
    }
  }
  window.WebSocket = Watched
}

// the accept window: "Match ready", "Time left to accept", an ACCEPT button
function acceptWindow() {
  for (const b of document.querySelectorAll('button')) {
    if (!/^\s*accept\s*$/i.test(b.textContent || '') || !b.offsetParent) continue
    const box = b.closest('[role="dialog"], [class*="Modal"], [class*="modal"]') || b.parentElement?.parentElement
    if (box && /match ready|time left to accept/i.test(box.textContent || '')) return true
  }
  return false
}

function checkFound() {
  if (byState) return
  const on = acceptWindow() || (!!document.querySelector('[class*="RosterList__Holder"]') && !!document.querySelector('[class*="HeaderProgressBar__"]'))
  if (on === found) return
  setFound(on)
  setTimeout(lookForMatch, on ? 300 : 3000)
}

function connectButton() {
  return document.querySelector<HTMLButtonElement>('div[class*="Ready__Container"] div[class*="SplitButton"] button[class*="SplitButton__MainButton"]') ||
    document.querySelector<HTMLButtonElement>('div[class*="Ready__Container"] button[class*="OptionButton"]')
}

function shadowButton(cls: string) {
  const host = document.createElement('div')
  host.className = cls
  const root = host.attachShadow({ mode: 'closed' })
  root.innerHTML = `<style>${BTN_CSS}</style><button type="button">${LOGO}<span></span></button>`
  return { host, button: root.querySelector('button')!, label: root.querySelector('span')! }
}

let copyBox: ReturnType<typeof shadowButton> | null = null

function decorateReady(room: string) {
  const ready = document.querySelector('div[class*="Ready__Container"]')
  if (!ready || !live || live.id !== room || !live.ip) {
    if (copyBox && copyBox.host.isConnected && (!live || !live.ip)) copyBox.host.remove()
    return
  }
  if (!copyBox) {
    copyBox = shadowButton('cs2v-copy-ip')
    copyBox.host.style.cssText = 'margin-top:8px'
    copyBox.button.addEventListener('click', () => {
      if (!live || !live.ip) return
      post(`cs2v-copy:${live.ip}:${live.port}`)
      copyBox!.label.textContent = tr('copied')
      setTimeout(() => copyBox && (copyBox.label.textContent = tr('copyip')), 2000)
    })
    copyBox.label.textContent = tr('copyip')
  }
  if (copyBox.host.parentElement !== ready) ready.appendChild(copyBox.host)
}

const watchAction = (actions: Element[]) => actions.find(a => !a.closest('a')) as HTMLElement | undefined

function watchDemo(id: string) {
  const m = location.pathname.match(ROOM)
  const box = m && m[1] === id && document.querySelector(SEL.finished)
  const watch = box && watchAction([...box.querySelectorAll(SEL.finishedAction)])
  if (!watch) return false
  ;(watch.querySelector('button') || watch).click()
  return true
}

// set when cs2voice opened this room to fetch the demo after a match, one click per page load
let wanted = ''

function watchWanted(room: string) {
  if (wanted === room && watchDemo(room)) wanted = ''
}

const openBoxes = new WeakMap<Element, ReturnType<typeof shadowButton>>()

function setOpenLabel(box: ReturnType<typeof shadowButton>, room: string) {
  const s = opening.get(room) || ''
  box.label.textContent = s === 'getting' ? tr('getting') : s === 'nodemo' ? tr('nodemo') : tr('open')
  box.button.disabled = s === 'getting'
}

function decorateFinished(room: string) {
  const box = document.querySelector(SEL.finished)
  if (!box) return
  let b = openBoxes.get(box)
  if (b && b.host.isConnected) {
    b.host.dataset.room = room
    return setOpenLabel(b, room)
  }
  b = shadowButton('cs2v-open')
  const mine = b
  b.host.style.cssText = 'margin:8px 0'
  b.host.dataset.room = room
  b.button.addEventListener('click', () => {
    const id = mine.host.dataset.room || ''
    if (!id || opening.get(id) === 'getting') return
    opening.set(id, 'getting')
    setOpenLabel(mine, id)
    post('cs2v-open:' + id)
  })
  openBoxes.set(box, b)
  setOpenLabel(b, room)
  const actions = [...box.querySelectorAll(SEL.finishedAction)]
  const watch = watchAction(actions)
  const back = actions.map(a => a.closest('a')).find(Boolean)
  if (watch) watch.after(b.host)
  else if (back) back.before(b.host)
  else box.appendChild(b.host)
}

export function decorateLive() {
  checkFound()
  const m = location.pathname.match(ROOM)
  if (!m) return
  decorateReady(m[1])
  decorateFinished(m[1])
  watchWanted(m[1])
}

export function initLive() {
  const room = location.pathname.match(ROOM)
  if (room && location.hash === WATCH_HASH) wanted = room[1]
  watchSocket()
  setInterval(checkFound, 1000)
  idleTimer = setTimeout(lookForMatch, 3000)
  ;(window as any).__cs2vJoin = () => {
    const b = connectButton()
    if (!b) return false
    b.click()
    return true
  }
  ;(window as any).__cs2vWatch = watchDemo
  try {
    window.chrome.webview.addEventListener('message', (e: MessageEvent) => {
      const d = e.data
      if (typeof d !== 'string' || !d.startsWith('cs2v-state:')) return
      const [id, s] = d.slice(11).split(':')
      if (!id) return
      if (s === 'getting' || s === 'nodemo') opening.set(id, s)
      else opening.delete(id)
      if (s === 'nodemo') setTimeout(() => { if (opening.get(id) === 'nodemo') opening.delete(id); decorateLive() }, 4000)
      decorateLive()
    })
  } catch {}
}
