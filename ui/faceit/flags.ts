import { fetch0 } from './net'
import { report } from './report'
import { esc } from './text'

export type FlagKind = 'country' | 'region'

let bundle: Promise<[string, string][]> | null = null
const flagUrls = new Map<string, Promise<string | null>>()

function chunks() {
  if (!bundle) {
    const srcs = [...new Set([...document.querySelectorAll<HTMLScriptElement>('script[src]')].map(s => s.src)
      .concat(performance.getEntriesByType('resource').map(e => e.name)).filter(n => /\/_next\/static\/chunks\/.+\.js/.test(n)))]
    bundle = Promise.all(srcs.map(s => fetch0(s).then(r => r.text()).then(t => [s, t] as [string, string]).catch(() => [s, ''] as [string, string])))
  }
  return bundle
}

async function resolveFlag(code: string, kind: FlagKind) {
  const all = await chunks()
  const map = all.find(([, t]) => t.includes('iconsColoured/flags/afghanistan.svg'))
  if (!map) return null
  const text = map[1], cut = text.indexOf('undefined:"fallback"')
  const base = map[0].slice(0, map[0].indexOf('/_next/') + 7)
  const names = kind === 'region' ? text.slice(cut, cut + 600) : text.slice(0, cut)
  const name = (names.match(new RegExp('[,{]' + code + ':"([a-z_]+)"')) || [])[1]
  const id = name && (text.match(new RegExp('"\\./iconsColoured/flags/' + name + '\\.svg":\\{id:\\(\\)=>(\\d+)')) || [])[1]
  if (!id) return null
  let def: string | null = null
  for (const [, t] of all) {
    const i = t.indexOf(',' + id + ',')
    if (i >= 0 && /^\w=>\{\w\.v\(/.test(t.slice(i + id.length + 2))) {
      def = t.slice(i, i + 400)
      break
    }
  }
  if (!def) return null
  const target = (def.match(/then\(\(\)=>\w\((\d+)\)/) || [])[1]
  const list = [...def.slice(0, def.indexOf('then(')).matchAll(/"(static\/chunks\/[^"]+)"/g)].map(m => base + m[1])
  const pool = list.length ? await Promise.all(list.map(u => fetch0(u).then(r => r.text()).catch(() => ''))) : all.map(([, t]) => t)
  for (const t of pool) {
    const m = t.match(new RegExp('[,\\[]' + target + ',\\w=>\\{\\w\\.q\\("([^"]+)"\\)'))
    if (m) return m[1]
  }
  return null
}

function flagUrl(code: string | undefined, kind: FlagKind) {
  code = String(code || '').toUpperCase()
  if (!/^[A-Z]{2,3}$/.test(code)) return Promise.resolve(null)
  const key = 'cs2v.f.' + kind + '.' + code
  let saved = null
  try { saved = localStorage.getItem(key) } catch {}
  if (saved) return Promise.resolve(saved)
  if (!flagUrls.has(key))
    flagUrls.set(key, resolveFlag(code, kind).then(u => {
      if (u) try { localStorage.setItem(key, u) } catch {}
      else report('flag not found in the bundle')
      return u
    }).catch(() => null))
  return flagUrls.get(key)!
}

export const flagImg = (code: string, kind: FlagKind) => `<img class="flag" data-code="${esc(code)}" data-kind="${kind}" alt="" width="24" height="16">`

export function hydrate(root: ParentNode) {
  for (const img of root.querySelectorAll<HTMLImageElement>('img.flag[data-code]:not([src])')) {
    flagUrl(img.dataset.code, img.dataset.kind as FlagKind).then(u => {
      if (!u) return img.remove()
      img.onerror = () => {
        try { localStorage.removeItem('cs2v.f.' + img.dataset.kind + '.' + String(img.dataset.code).toUpperCase()) } catch {}
        img.remove()
      }
      img.src = u
    })
  }
}
