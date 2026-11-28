import { useEffect, useLayoutEffect, useMemo, useRef, useState, useSyncExternalStore } from 'react'
import { send, type ExploreServer, type Incoming, type Region, type ServerInfo, type Visit } from './bridge'
import { remember, remembered, useUi } from './common'
import type { Key, T } from './i18n'
import { CheckIcon, CloseIcon, CopyIcon, LockIcon, PlayIcon, PlusIcon, RefreshIcon, SearchIcon, StarIcon, SteamIcon, TrashIcon } from './icons'
import { mapName, when } from './voice'

const REFRESH_MS = 20000
const EXPLORE_MS = 5 * 60000
const NOTE_MS = 4000
const JOIN_MS = 20000
const PAGE = 100

type Sort = 'ping' | 'players' | 'name'
type Tab = 'favourites' | 'explore' | 'history'

type Store = {
  servers: ServerInfo[] | null
  loading: boolean
  explore: ExploreServer[] | null
  exploreFailed: string[]
  probe: Record<string, ServerInfo>
  history: Visit[] | null
  regions: Region[] | null
  failed: string
  note: string
  joining: string
}

let store: Store = { servers: null, loading: false, explore: null, exploreFailed: [], probe: {}, history: null, regions: null, failed: '', note: '', joining: '' }
const subs = new Set<() => void>()
const update = (next: Partial<Store>) => {
  store = { ...store, ...next }
  subs.forEach(f => f())
}
const subscribe = (f: () => void) => {
  subs.add(f)
  return () => subs.delete(f)
}

export const serverMessage = (m: Incoming) => {
  if (m.type === 'servers') update({ servers: m.items, loading: false })
  else if (m.type === 'server_added') update({ note: m.why === 'bad' ? 'bad' : m.why === 'dup' ? 'dup' : '' })
  else if (m.type === 'server_import') update({ note: m.added ? `import:${m.added}` : 'import:0' })
  else if (m.type === 'server_probe') {
    const probe = { ...store.probe }
    for (const x of m.items) probe[x.addr] = x
    update({ probe })
  } else if (m.type === 'server_history') update({ history: m.items })
  else if (m.type === 'explore') update({ explore: m.items, exploreFailed: m.failed })
  else if (m.type === 'regions') update({ regions: m.items, failed: m.failed })
  else return false
  return true
}

type Row = {
  addr: string
  name: string
  map: string
  players: number
  max: number
  bots: number
  ping: number
  lock: boolean
  state: 'up' | 'down' | 'wait'
  provider: string
  city: string
  cat: string
  at?: number
}

const CATS: { id: string; label?: string; key?: Key }[] = [
  { id: 'dm', label: 'DM' },
  { id: 'retake', label: 'Retake' },
  { id: 'surf', label: 'Surf' },
  { id: 'arena', label: 'Arena' },
  { id: 'bhop', label: 'Bhop' },
  { id: 'kz', label: 'KZ' },
  { id: 'awp', label: 'AWP' },
  { id: 'aim', label: 'Aim' },
  { id: 'execute', label: 'Execute' },
  { id: 'matches', key: 'catMatches' },
  { id: 'hns', label: 'HNS' },
  { id: 'jail', label: 'Jailbreak' },
  { id: 'zombie', key: 'catZombie' },
  { id: 'deathrun', label: 'Deathrun' },
  { id: 'minigames', key: 'catMinigames' },
  { id: 'knife', key: 'catKnife' },
  { id: 'public', key: 'catPublic' },
  { id: 'other', key: 'catOther' },
]

const MODES: Record<string, string> = {
  DM: 'dm', MULTICFGDM: 'dm', PISTOLDM: 'dm', HSDM: 'dm', AIMDM: 'aim', AWPDM: 'awp', AWP: 'awp',
  ARENA: 'arena', DUELS: 'arena', DUELS2X2: 'arena', RETAKE: 'retake', PISTOLRETAKE: 'retake', RETAKECARDS: 'retake', CLUTCH: 'retake',
  EXECUTE: 'execute', RUSH: 'execute', '5X5': 'matches', '2X2': 'matches', MMDISCORD: 'matches', SURF: 'surf', SURFCOMBAT: 'surf',
  BHOP: 'bhop', KZ: 'kz', HNS: 'hns', JAIL: 'jail', MANIAC: 'minigames', MINIGAMES: 'minigames', DEATHRUN: 'deathrun', KNIFE: 'knife',
  PUBLIC: 'public', LOUNGE: 'other',
}

const GUESS: [RegExp, string][] = [
  [/\bsurf|^surf_/, 'surf'],
  [/\bbhop|^bhop_/, 'bhop'],
  [/\bkz\b|^kz_|climb/, 'kz'],
  [/retake/, 'retake'],
  [/execute/, 'execute'],
  [/\barena\b|1v1|\bduel|^am_|^aim_arena/, 'arena'],
  [/\bhns\b|hide ?n ?seek/, 'hns'],
  [/\bjail|^jb_/, 'jail'],
  [/zombie|^ze_|^zm_/, 'zombie'],
  [/deathrun|^dr_/, 'deathrun'],
  [/minigame|^mg_/, 'minigames'],
  [/\bknife/, 'knife'],
  [/\bawp\b|^awp_/, 'awp'],
  [/\baim\b|^aim_/, 'aim'],
  [/\bdm\b|ffa|deathmatch|multicfg|warmup/, 'dm'],
  [/5v5|5x5|2v2|2x2|wingman|\bpug|scrim|pracc|\bmix\b/, 'matches'],
  [/public|casual|classic/, 'public'],
]

const guess = (name: string, map: string) => {
  const text = `${name} ${map}`.toLowerCase()
  for (const [re, cat] of GUESS) if (re.test(text) || re.test(map.toLowerCase())) return cat
  return 'other'
}

const categoryOf = (provider: string, mode: string, name: string, map: string) => {
  if (provider === 'cybershoke' && MODES[mode]) return MODES[mode]
  if (provider === 'warmup') return mode === 'AIM-DM' ? 'aim' : 'dm'
  return guess(name, map)
}

const PROVIDERS: Record<string, string> = { warmup: 'WarmupServer', cybershoke: 'CYBERSHOKE' }

const isMap = (m: string) => /^(de|cs|ar)_/.test(m)

const pingClass = (ms: number) => (ms < 0 ? 'none' : ms < 60 ? 'good' : ms < 120 ? '' : 'bad')

const noteText = (note: string, t: T) => {
  if (note === 'bad') return t('serversBad')
  if (note === 'dup') return t('serversDup')
  if (note === 'import:0') return t('serversImportNone')
  if (note.startsWith('import:')) return t('serversImported', { n: note.slice(7) })
  return ''
}

const join = (addr: string, name: string) => {
  send({ type: 'server_join', addr, name })
  update({ joining: addr })
  window.setTimeout(() => store.joining === addr && update({ joining: '' }), JOIN_MS)
}

const fromInfo = (s: ServerInfo, base?: Partial<Row>): Row => ({
  addr: s.addr,
  name: s.ok ? (s.name ?? s.addr) : (base?.name ?? s.addr),
  map: s.ok ? (s.map ?? '') : (base?.map ?? ''),
  players: s.ok ? (s.players ?? 0) : (base?.players ?? 0),
  max: s.ok ? (s.max ?? 0) - (s.bots ?? 0) : (base?.max ?? 0),
  bots: s.ok ? (s.bots ?? 0) : 0,
  ping: s.ok ? (s.ping ?? -1) : -1,
  lock: !!s.lock,
  state: s.ok ? 'up' : 'down',
  provider: base?.provider ?? '',
  city: base?.city ?? '',
  cat: base?.cat ?? categoryOf('', '', `${s.name ?? ''} ${s.tags ?? ''}`, s.map ?? ''),
  at: base?.at,
})

function SlideTabs(props: { tabs: { id: Tab; label: string }[]; on: Tab; onPick: (t: Tab) => void }) {
  const { tabs, on, onPick } = props
  const ref = useRef<HTMLElement>(null)
  const [bar, setBar] = useState<{ x: number; w: number } | null>(null)
  useLayoutEffect(() => {
    const nav = ref.current
    if (!nav) return
    const place = () => {
      const b = nav.querySelector<HTMLElement>('button.on')
      if (b) setBar({ x: b.offsetLeft, w: b.offsetWidth })
    }
    place()
    const watch = new ResizeObserver(place)
    nav.querySelectorAll('button').forEach(b => watch.observe(b))
    return () => watch.disconnect()
  }, [on, tabs.map(x => x.label).join()])
  return (
    <nav className="tabs srv-tabs" ref={ref} role="tablist">
      {bar && <span className="tab-bar" style={{ transform: `translateX(${bar.x}px)`, width: bar.w }} />}
      {tabs.map(x => (
        <button key={x.id} className={on === x.id ? 'on' : ''} onClick={() => onPick(x.id)} role="tab" aria-selected={on === x.id}>
          {x.label}
        </button>
      ))}
    </nav>
  )
}

function ServerRow(props: { r: Row; art: boolean; joining: string; fav: boolean; tab: Tab }) {
  const { r, art, joining, fav, tab } = props
  const { t, lang } = useUi()
  const [armed, setArmed] = useState(false)
  const [copied, setCopied] = useState(false)
  useEffect(() => {
    if (!armed) return
    const id = window.setTimeout(() => setArmed(false), 3000)
    return () => clearTimeout(id)
  }, [armed])
  useEffect(() => {
    if (!copied) return
    const id = window.setTimeout(() => setCopied(false), 1600)
    return () => clearTimeout(id)
  }, [copied])
  const map = r.map ? (isMap(r.map) ? mapName(r.map, t) : r.map) : ''
  const up = r.state !== 'down'
  const full = up && r.max > 0 && r.players >= r.max
  const cat = CATS.find(c => c.id === r.cat)
  const remove = () => {
    send({ type: 'server_remove', addr: r.addr })
    update({ servers: (store.servers ?? []).filter(x => x.addr !== r.addr) })
  }
  return (
    <li className={`srv-row${up ? '' : ' off'}`}>
      <div className="srv-line">
        <div className="srv-info">
          <span className="srv-art">{art && r.map && <img src={`https://cs2voice-maps.example/${r.map}.png`} alt="" />}</span>
          <span className="srv-name">
            <b>{r.name}</b>
            <small>
              {cat && r.cat !== 'other' && <span className="srv-cat">{cat.label ?? t(cat.key!)}</span>}
              {r.lock && <LockIcon />}
              {r.state === 'down' ? t('serversNoAnswer') : map}
              {r.city && <span>{r.city}</span>}
              {r.provider && <span className="srv-prov">{PROVIDERS[r.provider] ?? r.provider}</span>}
              {tab === 'history' && r.at ? <span>{when(r.at, t, lang)}</span> : <span className="srv-addr">{r.addr}</span>}
            </small>
          </span>
          {up && r.max > 0 ? (
            <span className={`srv-count${full ? ' full' : ''}`}>
              <b>
                {r.players}
                <i>/{r.max}</i>
              </b>
              {r.bots > 0 && <small>{t('serversBots', { n: r.bots })}</small>}
            </span>
          ) : (
            <span />
          )}
          <span className={`srv-ping ${pingClass(r.ping)}`}>{r.ping >= 0 ? <>{r.ping}<i>ms</i></> : '–'}</span>
        </div>
        <span className="srv-tools">
          {tab === 'favourites' ? (
            <button
              className={`ck-icon${armed ? ' danger' : ''}`}
              onClick={() => (armed ? remove() : setArmed(true))}
              aria-label={armed ? t('serversRemoveConfirm') : t('serversRemove')}
            >
              <TrashIcon />
              {armed && <span>{t('serversRemoveConfirm')}</span>}
            </button>
          ) : (
            <button
              className={`ck-icon srv-star${fav ? ' on' : ''}`}
              onClick={() => (fav ? remove() : send({ type: 'server_add', text: r.addr }))}
              aria-label={fav ? t('serversUnfav') : t('serversFav')}
              aria-pressed={fav}
            >
              <StarIcon />
            </button>
          )}
          <button
            className="ck-icon"
            onClick={() => {
              send({ type: 'copy', text: `connect ${r.addr}` })
              setCopied(true)
            }}
            aria-label={t('liveCopyIp')}
          >
            {copied ? <CheckIcon /> : <CopyIcon />}
          </button>
          <button className={`srv-join${joining === r.addr ? ' busy' : ''}`} onClick={() => join(r.addr, r.name)} disabled={!!joining} aria-label={joining === r.addr ? t('serversJoining') : undefined}>
            <PlayIcon />
            {t('liveJoin')}
          </button>
        </span>
      </div>
    </li>
  )
}

function Regions(props: { list: Region[] | null; failed: string }) {
  const { list, failed } = props
  const { t } = useUi()
  const [want, setWant] = useState<Set<string> | null>(null)
  const [busy, setBusy] = useState(false)
  const blocked = useMemo(() => new Set((list ?? []).filter(r => r.blocked).map(r => r.id)), [list])
  useEffect(() => {
    setBusy(false)
    setWant(null)
  }, [list, failed])
  const picked = want ?? blocked
  const changed = !!want && (want.size !== blocked.size || [...want].some(id => !blocked.has(id)))
  const stale = (list ?? []).some(r => r.partial)
  const sorted = useMemo(() => [...(list ?? [])].sort((a, b) => (a.ping < 0 ? 1e4 : a.ping) - (b.ping < 0 ? 1e4 : b.ping)), [list])
  const toggle = (id: string) =>
    setWant(w => {
      const next = new Set(w ?? blocked)
      if (next.has(id)) next.delete(id)
      else next.add(id)
      return next
    })
  const apply = (ids: string[]) => {
    setBusy(true)
    send({ type: 'regions_block', ids })
  }
  return (
    <aside className="srv-regions">
      <header>
        <h2>{t('regions')}</h2>
        <button className="ck-icon" onClick={() => send({ type: 'regions' })} aria-label={t('serversRefresh')}>
          <RefreshIcon />
        </button>
      </header>
      <p className="srv-hint">{t('regionsHint')}</p>
      {!list && <p className="srv-wait">{t('regionsPinging')}</p>}
      {list && !list.length && <p className="srv-wait">{t('regionsNone')}</p>}
      <ul>
        {sorted.map(r => {
          const on = picked.has(r.id)
          return (
            <li key={r.id}>
              <button className={`srv-region${on ? ' on' : ''}${r.blocked ? ' was' : ''}`} onClick={() => toggle(r.id)} aria-pressed={on} disabled={busy}>
                <span className="srv-box">{on && <CheckIcon />}</span>
                <span className="srv-city">
                  <b>{r.city}</b>
                  {r.country && <small>{r.country}</small>}
                </span>
                {r.blocked && <span className="srv-tag">{t('regionsBlocked')}</span>}
                <span className={`srv-ping ${pingClass(r.ping)}`}>{r.ping >= 0 ? <>{r.ping}<i>ms</i></> : '–'}</span>
              </button>
            </li>
          )
        })}
      </ul>
      {(changed || failed || stale || blocked.size > 0) && (
        <footer>
          {failed && !changed && <p className="srv-error">{failed === 'cancelled' ? t('regionsCancelled') : t('regionsFailed')}</p>}
          {stale && !changed && !failed && <p className="srv-error">{t('regionsStale')}</p>}
          <span className="srv-actions">
            {changed ? (
              <>
                <button className="ghost" onClick={() => setWant(null)} disabled={busy}>
                  {t('cancel')}
                </button>
                <button className="go" onClick={() => apply([...picked])} disabled={busy}>
                  {picked.size ? t('regionsApply', { n: picked.size }) : t('regionsUnblockAll')}
                </button>
              </>
            ) : (
              <>
                {stale && (
                  <button className="ghost" onClick={() => apply([...blocked])} disabled={busy}>
                    {t('regionsAgain')}
                  </button>
                )}
                {blocked.size > 0 && (
                  <button className="ghost" onClick={() => apply([])} disabled={busy}>
                    {t('regionsUnblockAll')}
                  </button>
                )}
              </>
            )}
          </span>
          {(changed || stale || blocked.size > 0) && <small>{t('regionsAdmin')}</small>}
        </footer>
      )}
    </aside>
  )
}

export function ServersPage(props: { art: Record<string, boolean> }) {
  const { art } = props
  const { t } = useUi()
  const s = useSyncExternalStore(subscribe, () => store)
  const [tab, setTab] = useState<Tab>('favourites')
  const [text, setText] = useState('')
  const [query, setQuery] = useState('')
  const [cat, setCat] = useState('all')
  const [provider, setProvider] = useState(() => remembered('serversProvider', 'all') || 'all')
  const [shown, setShown] = useState(PAGE)
  const [sort, setSort] = useState<Sort>(() => (remembered('serversSort', 'ping') as Sort) || 'ping')
  const [stamp, setStamp] = useState(0)
  const order = useRef<{ key: string; addrs: string[] }>({ key: '', addrs: [] })

  useEffect(() => {
    const go = () => {
      if (document.hidden) return
      update({ loading: true })
      send({ type: 'servers' })
    }
    go()
    if (!store.regions) send({ type: 'regions' })
    if (!store.history) send({ type: 'server_history' })
    if (!store.explore) send({ type: 'explore' })
    const id = window.setInterval(go, REFRESH_MS)
    return () => clearInterval(id)
  }, [])

  useEffect(() => {
    if (tab !== 'explore') return
    send({ type: 'explore' })
    const id = window.setInterval(() => !document.hidden && send({ type: 'explore' }), EXPLORE_MS)
    return () => clearInterval(id)
  }, [tab])

  useEffect(() => {
    if (!s.note) return
    const id = window.setTimeout(() => update({ note: '' }), NOTE_MS)
    return () => clearTimeout(id)
  }, [s.note])

  useEffect(() => {
    setCat('all')
    setShown(PAGE)
  }, [tab])

  const favs = useMemo(() => new Set((s.servers ?? []).map(x => x.addr)), [s.servers])

  const known = useMemo(() => new Map((s.explore ?? []).map(x => [x.addr, x])), [s.explore])
  const unique = <T extends { addr: string }>(list: T[]) => [...new Map(list.map(x => [x.addr, x] as const)).values()]

  const rows = useMemo<Row[]>(() => {
    const own = (addr: string, name: string, map: string) => {
      const k = known.get(addr)
      return k ? { provider: k.provider, city: k.city, cat: categoryOf(k.provider, k.mode, k.name, k.map) } : { provider: '', city: '', cat: guess(name, map) }
    }
    if (tab === 'favourites') return (s.servers ?? []).map(x => fromInfo(x, own(x.addr, `${x.name ?? ''} ${x.tags ?? ''}`, x.map ?? '')))
    if (tab === 'history')
      return unique(s.history ?? []).map(v => {
        const p = s.probe[v.addr]
        const base = { name: v.name || v.addr, at: v.at, ...own(v.addr, p?.ok ? `${p.name ?? ''} ${p.tags ?? ''}` : v.name, p?.map ?? '') }
        return p ? fromInfo(p, base) : { ...base, addr: v.addr, map: '', players: 0, max: 0, bots: 0, ping: -1, lock: false, state: 'wait' as const }
      })
    return unique(s.explore ?? []).map(x => {
      const base = { name: x.name, map: x.map, players: x.players, max: x.max, provider: x.provider, city: x.city, cat: categoryOf(x.provider, x.mode, x.name, x.map) }
      const p = s.probe[x.addr]
      if (p?.ok) {
        const live = fromInfo(p, base)
        return { ...live, name: x.name, max: x.max || live.max }
      }
      return { ...base, addr: x.addr, bots: 0, ping: -1, lock: false, state: 'wait' as const }
    })
  }, [tab, s.servers, s.history, s.explore, s.probe, known])

  const mine = useMemo(() => (provider === 'all' ? rows : rows.filter(r => r.provider === provider)), [rows, provider])

  const chips = useMemo(() => {
    const n = new Map<string, number>()
    for (const r of mine) n.set(r.cat, (n.get(r.cat) ?? 0) + 1)
    return CATS.filter(c => n.has(c.id))
      .map(c => ({ ...c, n: n.get(c.id)! }))
      .sort((a, b) => (a.id === 'other' ? 1 : b.id === 'other' ? -1 : b.n - a.n))
  }, [mine])

  const filtered = useMemo(() => {
    const q = query.trim().toLowerCase()
    return mine.filter(
      r =>
        (cat === 'all' || r.cat === cat) &&
        (!q || r.name.toLowerCase().includes(q) || r.map.toLowerCase().includes(q) || r.city.toLowerCase().includes(q) || r.addr.includes(q)),
    )
  }, [mine, cat, query])

  // Rows keep their order while ping and players update. They re-sort when the filter or sort
  // changes, on refresh, and once when the first pings arrive.
  const list = useMemo(() => {
    const sorted = () => {
      const out = [...filtered]
      const down = (r: Row) => (r.state === 'down' ? 1 : 0)
      if (tab === 'history' && sort === 'ping') return out
      if (sort === 'ping') out.sort((a, b) => down(a) - down(b) || (a.ping < 0 ? 1e4 : a.ping) - (b.ping < 0 ? 1e4 : b.ping) || b.players - a.players)
      else if (sort === 'players') out.sort((a, b) => down(a) - down(b) || b.players - a.players)
      else out.sort((a, b) => down(a) - down(b) || a.name.localeCompare(b.name))
      return out
    }
    const pinged = sort === 'ping' && filtered.some(r => r.ping >= 0)
    const key = [tab, provider, cat, query, sort, stamp, pinged].join('|')
    const byAddr = new Map(filtered.map(r => [r.addr, r]))
    if (key !== order.current.key) {
      const out = sorted()
      order.current = { key, addrs: out.map(r => r.addr) }
      return out
    }
    const kept = order.current.addrs.filter(a => byAddr.has(a))
    const seen = new Set(kept)
    const added = sorted().filter(r => !seen.has(r.addr))
    order.current.addrs = [...kept, ...added.map(r => r.addr)]
    return order.current.addrs.map(a => byAddr.get(a)!)
  }, [filtered, sort, tab, provider, cat, query, stamp])

  const visible = list.slice(0, shown)
  const probeKey = useMemo(() => {
    if (tab === 'favourites') return ''
    const pool = tab === 'explore' ? [...filtered].sort((a, b) => b.players - a.players) : filtered
    return pool
      .slice(0, shown)
      .map(r => r.addr)
      .join(',')
  }, [tab, filtered.length, cat, provider, query, shown, tab === 'explore' ? s.explore : s.history])

  useEffect(() => {
    if (!probeKey) return
    const addrs = probeKey.split(',')
    const go = () => !document.hidden && send({ type: 'server_probe', addrs })
    const first = window.setTimeout(go, 250)
    const id = window.setInterval(go, REFRESH_MS)
    return () => {
      clearTimeout(first)
      clearInterval(id)
    }
  }, [probeKey])

  useEffect(() => {
    for (const r of visible) if (r.map && isMap(r.map) && !art[r.map]) send({ type: 'art', map: r.map })
  }, [probeKey, s.servers])

  const reload = () => {
    if (tab === 'favourites') {
      update({ loading: true })
      send({ type: 'servers' })
    } else if (tab === 'explore') send({ type: 'explore', force: true })
    else send({ type: 'server_history' })
    if (probeKey) send({ type: 'server_probe', addrs: probeKey.split(',') })
    setStamp(n => n + 1)
  }
  const pick = (next: Tab) => {
    setTab(next)
  }
  const add = () => {
    if (!text.trim()) return
    send({ type: 'server_add', text })
    setText('')
  }
  const note = noteText(s.note, t)
  const playing = filtered.reduce((n, r) => n + (r.state !== 'down' ? r.players : 0), 0)
  const failed = s.exploreFailed.map(id => PROVIDERS[id] ?? id)
  const loadingList = tab === 'explore' ? !s.explore : tab === 'history' ? !s.history : !s.servers

  return (
    <main className="main ck-main srv-page">
      <header className="ck-head">
        <span className="ck-title">
          <h1>{t('servers')}</h1>
        </span>
        <nav className="srv-providers" aria-label={t('serversProvider')}>
          {(['all', ...Object.keys(PROVIDERS)] as string[]).map(id => (
            <button
              key={id}
              className={provider === id ? 'on' : ''}
              aria-pressed={provider === id}
              onClick={() => {
                setProvider(id)
                setCat('all')
                setShown(PAGE)
                remember('serversProvider', id)
              }}
            >
              {id === 'all' ? t('serversAllProviders') : PROVIDERS[id]}
            </button>
          ))}
        </nav>
        <form
          className="srv-add"
          onSubmit={e => {
            e.preventDefault()
            add()
          }}
        >
          <input value={text} onChange={e => setText(e.target.value)} placeholder={t('serversAddHint')} spellCheck={false} aria-label={t('serversAddHint')} />
          <button type="submit" className="ghost" disabled={!text.trim()}>
            <PlusIcon />
            {t('serversAdd')}
          </button>
        </form>
        <button className="ghost ck-folder" onClick={() => send({ type: 'server_steam' })}>
          <SteamIcon size={15} />
          {t('serversSteam')}
        </button>
      </header>
      {note && <div className="ck-toast" role="status">{note}</div>}
      <div className="srv-body">
        <section className="srv-list">
          <SlideTabs
            tabs={[
              { id: 'favourites', label: t('serversFavourites') },
              { id: 'explore', label: t('serversExplore') },
              { id: 'history', label: t('serversHistory') },
            ]}
            on={tab}
            onPick={pick}
          />
          <nav className="ck-chips srv-chips" onWheel={e => e.deltaY && (e.currentTarget.scrollLeft += e.deltaY)}>
            <button className={cat === 'all' ? 'on' : ''} onClick={() => setCat('all')}>
              {t('clipsAll')}
              <small>{mine.length}</small>
            </button>
            {chips.map(c => (
              <button key={c.id} className={cat === c.id ? 'on' : ''} onClick={() => setCat(cat === c.id ? 'all' : c.id)}>
                {c.label ?? t(c.key!)}
                <small>{c.n}</small>
              </button>
            ))}
          </nav>
          <div className="srv-bar">
            <label className="ck-search">
              <SearchIcon />
              <input value={query} onChange={e => (setQuery(e.target.value), setShown(PAGE))} placeholder={t('serversSearch')} spellCheck={false} />
              {query && (
                <button onClick={() => setQuery('')} aria-label={t('close')}>
                  <CloseIcon />
                </button>
              )}
            </label>
            <select
              className="ck-sort"
              value={sort}
              onChange={e => {
                setSort(e.target.value as Sort)
                remember('serversSort', e.target.value)
              }}
              aria-label={t('serversSort')}
            >
              <option value="ping">{tab === 'history' ? t('serversByRecent') : t('serversByPing')}</option>
              <option value="players">{t('serversByPlayers')}</option>
              <option value="name">{t('serversByName')}</option>
            </select>
            <button className={`ck-icon srv-refresh${tab === 'favourites' && s.loading ? ' busy' : ''}`} onClick={reload} aria-label={t('serversRefresh')}>
              <RefreshIcon />
            </button>
            <span className={`srv-sum${failed.length && tab === 'explore' ? ' bad' : ''}`} role="status">
              {failed.length && tab === 'explore'
                ? t('serversListFailed', { name: failed.join(', ') })
                : mine.length > 0 && t(tab === 'favourites' ? 'serversTotal' : 'serversCount', { n: filtered.length, p: playing })}
            </span>
          </div>
          {loadingList && <p className="srv-wait">{t('serversLoading')}</p>}
          {!loadingList && !rows.length && <p className="srv-wait">{tab === 'history' ? t('serversHistoryEmpty') : tab === 'explore' ? t('serversExploreEmpty') : t('serversEmpty')}</p>}
          {rows.length > 0 && !list.length && <p className="srv-wait">{t('serversNoMatch')}</p>}
          <ul>
            {visible.map(r => (
              <ServerRow key={r.addr} r={r} art={!!r.map && !!art[r.map]} joining={s.joining} fav={favs.has(r.addr)} tab={tab} />
            ))}
          </ul>
          {list.length > shown && (
            <button className="ghost srv-more" onClick={() => setShown(n => n + PAGE)}>
              {t('serversMore', { n: Math.min(PAGE, list.length - shown) })}
            </button>
          )}
        </section>
        <Regions list={s.regions} failed={s.failed} />
      </div>
    </main>
  )
}
