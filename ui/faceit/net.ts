import { BOOT_ANY, BOOT_USER, CAMEL, CAMEL_PATHS, PLAIN, SESSION, START_PAGE } from './contract'
import { post, report } from './report'
import { hooks } from './state'

type Copy = { at: number; text: string | null; accept: string; boot: boolean; url?: string; p?: Promise<boolean> }
type Xhr = XMLHttpRequest & { __cs2vIn?: boolean; __cs2vUrl?: string; __cs2vGet?: boolean; __cs2vAccept?: string }

export const fetch0 = window.fetch

// Early API requests and the saved page copy that made FACEIT open faster. Off: they add
// requests on top of the page's own, and FACEIT throttles. Ad and tracker blocking is separate.
const FAST = false

export const get = async (url: string) => {
  const r = await fetch0(url, { credentials: 'include' })
  if (!r.ok) throw new Error(String(r.status))
  return r.json()
}

const waiting: { url: string; ok: (j: any) => void; fail: (e: unknown) => void }[] = []
let active = 0
// 429 cooldowns per endpoint family: the limit is shared with FACEIT's own pages
const blocked = new Map<string, number>()
const family = (url: string) => (url.match(/^\/api\/(statistics|match-history)\//) || [])[1] || ''

export const cooldown = (url: string) => Math.max(0, (blocked.get(family(url)) || 0) - Date.now())

export function later(url: string): Promise<any> {
  return new Promise((ok, fail) => {
    waiting.push({ url, ok, fail })
    pump()
  })
}

function pump() {
  while (active < 2 && waiting.length) {
    const job = waiting.shift()!
    active++
    ;(async () => {
      for (let attempt = 0; ; attempt++) {
        const fam = family(job.url)
        if (fam && Date.now() < (blocked.get(fam) || 0)) throw new Error('429')
        const r = await fetch0(job.url, { credentials: 'include' })
        if (r.status === 429) {
          const after = Number(r.headers.get('retry-after')) || 2
          if (after > 5 || attempt >= 2) {
            if (fam) blocked.set(fam, Date.now() + Math.max(after, 15) * 1000)
            report(fam === 'match-history' ? 'history rate limited' : 'stats rate limited')
            throw new Error('429')
          }
          await new Promise(w => setTimeout(w, after * 1000))
          continue
        }
        if (!r.ok) throw new Error(String(r.status))
        return r.json()
      }
    })().then(job.ok, job.fail).finally(() => {
      active--
      pump()
    })
  }
}

const warm = new Map<string, Copy>()
const DATED = /\d{4}-\d{2}-\d{2}T|^\d{10,}$/
const BOOT = START_PAGE.test(location.pathname)

function warmKey(u: string) {
  try {
    const x = new URL(u, location.origin)
    if (x.origin !== location.origin || !x.pathname.startsWith('/api/') || x.pathname === '/api/time') return null
    if (/^\/api\/match-history\/v5\/players\/[^/]+\/history$/.test(x.pathname) && x.searchParams.get('size') === '16')
      return 'hist:' + x.pathname + ':' + x.searchParams.get('page')
    for (const v of x.searchParams.values()) if (DATED.test(v)) return null
    return x.pathname + x.search
  } catch {}
  return null
}

const acceptFor = (u: string) => CAMEL_PATHS.test(new URL(u, location.origin).pathname) ? CAMEL : PLAIN

function prewarm(u: string) {
  if (!FAST) return
  const k = warmKey(u)
  if (!k || (warm.has(k) && Date.now() - warm.get(k)!.at < 30000)) return
  const accept = acceptFor(u)
  const entry: Copy = { at: Date.now(), text: null, accept, boot: BOOT && performance.now() < 4000 }
  const headers: Record<string, string> = { Accept: accept, 'faceit-referer': 'web-next' }
  if (/^\/api\/flags\//.test(new URL(u, location.origin).pathname)) headers['anonymous-id'] = (document.cookie.match(/(?:^|; )anon=([^;]+)/) || [])[1] || ''
  entry.p = fetch0(u, { credentials: 'include', headers }).then(r => r.ok ? r.text() : null).then(text => {
    if (!text) return false
    entry.text = text
    entry.url = new URL(u, location.origin).href
    entry.at = Date.now()
    if (SESSION.test(u)) try { hooks.session(JSON.parse(text)) } catch {}
    return true
  }).catch(() => false)
  warm.set(k, entry)
}

let booted = ''
export function bootUser(id: string, region: string) {
  if (!BOOT || !id || !region || booted === id + region) return
  booted = id + region
  for (const u of BOOT_USER) prewarm(u.replace(/\{U\}/g, id).replace(/\{R\}/g, region))
}

let warmed = ''
export function warmPanel(id: string) {
  if (warmed === id) return
  warmed = id
  const iso = (t: number) => new Date(t).toISOString().replace(/\.\d+Z$/, 'Z')
  prewarm(`/api/match/v1/matches/groupByState?userId=${id}`)
  prewarm(`/api/match-history/v5/players/${id}/history?page=0&size=16&to=${encodeURIComponent(iso(Date.now()))}&from=${encodeURIComponent(iso(Date.now() - 365 * 86400000))}&playerId=${id}`)
}

function boot() {
  for (const u of BOOT_ANY) prewarm(u)
  try {
    const last = JSON.parse(localStorage.getItem('cs2v.me') || 'null')
    if (last) bootUser(last.id, last.region)
  } catch {}
  const copy = () => document.querySelector<HTMLMetaElement>('meta[name="cs2v-cached"]')
  addEventListener('load', () => setTimeout(() => {
    const m = copy()
    if (m && Date.now() / 1000 - Number(m.content) < 3600) return
    fetch0(location.pathname, { credentials: 'include', headers: { Accept: 'text/html' }, cache: 'no-store' }).then(r => r.ok ? r.text() : null).then(t => {
      if (t && t.startsWith('<!DOCTYPE html>')) post('cs2v-html:' + location.pathname + '\n' + t)
    }).catch(() => {})
  }, 4000))
  addEventListener('error', e => {
    const el = e.target as HTMLScriptElement | null
    if (!el || el.tagName !== 'SCRIPT' || !/\/_next\/static\//.test(el.src || '') || !copy()) return
    post('cs2v-html-bad:' + location.pathname)
    let again = false
    try { again = !sessionStorage.getItem('cs2v.reloaded') && (sessionStorage.setItem('cs2v.reloaded', '1'), true) } catch {}
    if (again) setTimeout(() => location.reload(), 300)
  }, true)
  setTimeout(() => {
    for (const [k, e] of warm) if (!k.startsWith('hist:') && e.boot) report('startup copy unused: ' + k.replace(/[0-9a-f]{8}-[0-9a-f-]{27}/g, '{U}').split('?')[0])
  }, 15000)
}

const nextPage = (u: string) => u.replace(/([?&]page=)(\d+)/, (_, a, b) => a + (Number(b) + 1))

function serve(x: Xhr, hit: Copy) {
  try {
    const text = hit.text!
    const body = x.responseType === 'json' ? JSON.parse(text) : text
    const def = (k: string, v: unknown) => Object.defineProperty(x, k, { configurable: true, get: () => v })
    def('readyState', 4)
    def('status', 200)
    def('statusText', 'OK')
    def('responseURL', hit.url)
    def('response', body)
    if (x.responseType === '' || x.responseType === 'text') def('responseText', text)
    x.getAllResponseHeaders = () => 'content-type: application/json\r\n'
    x.getResponseHeader = n => /^content-type$/i.test(n) ? 'application/json' : null
    setTimeout(() => {
      for (const t of ['readystatechange', 'load', 'loadend']) x.dispatchEvent(new ProgressEvent(t))
    }, 0)
    return true
  } catch {
    return false
  }
}

function hookXhr() {
  const proto = XMLHttpRequest.prototype as Xhr
  const nativeOpen = proto.open
  let openImpl = nativeOpen
  const ourOpen = function (this: Xhr, method: string, url: string | URL) {
    if (this.__cs2vIn) return nativeOpen.apply(this, arguments as any)
    this.__cs2vIn = true
    this.__cs2vUrl = String(url)
    this.__cs2vGet = String(method).toUpperCase() === 'GET'
    this.__cs2vAccept = PLAIN
    try {
      return openImpl.apply(this, arguments as any)
    } finally {
      this.__cs2vIn = false
    }
  }
  Object.defineProperty(proto, 'open', { configurable: true, enumerable: true, get: () => ourOpen, set: v => { openImpl = v } })

  const setHeader = proto.setRequestHeader
  proto.setRequestHeader = function (this: Xhr, k: string, v: string) {
    if (/^accept$/i.test(k)) this.__cs2vAccept = String(v)
    return setHeader.call(this, k, v)
  }

  const watch = (x: Xhr, k: string | null | false | undefined) => x.addEventListener('load', () => {
    if (k && k.startsWith('hist:') && x.status === 200) prewarm(nextPage(x.__cs2vUrl!))
    if (!SESSION.test(x.responseURL)) return
    try { hooks.session(x.responseType === 'json' ? x.response : JSON.parse(x.responseText)) } catch {}
  })

  const send = proto.send
  proto.send = function (this: Xhr) {
    const args = arguments as any
    const url = this.__cs2vUrl
    const k = this.__cs2vGet && url && warmKey(url)
    const hit = k && warm.get(k)
    const reuse = k && !k.startsWith('hist:')
    if (hit && hit.accept === this.__cs2vAccept && Date.now() - hit.at < (reuse && hit.text ? 3000 : 60000)) {
      if (reuse) hit.boot = false
      else warm.delete(k)
      const go = () => {
        if (hit.text && serve(this, hit)) {
          if (k.startsWith('hist:')) prewarm(nextPage(url!))
          if (SESSION.test(url!)) try { hooks.session(JSON.parse(hit.text)) } catch {}
          return
        }
        watch(this, k)
        send.apply(this, args)
      }
      if (hit.text) go()
      else hit.p!.then(go)
      return
    }
    watch(this, k)
    return send.apply(this, args)
  }
}

export function initNet() {
  window.fetch = function (this: unknown, ...args: Parameters<typeof fetch>) {
    const p = fetch0.apply(this, args)
    const input = args[0]
    const url = typeof input === 'string' ? input : (input && (input as Request).url) || ''
    if (SESSION.test(url)) p.then(r => r.clone().json()).then(j => hooks.session(j)).catch(() => {})
    return p
  }
  if (BOOT && FAST) boot()
  hookXhr()
}
