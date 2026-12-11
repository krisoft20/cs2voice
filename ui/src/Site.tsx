import { useEffect, useLayoutEffect, useRef, useState } from 'react'
import { send, type Repeek } from './bridge'
import { useUi } from './common'
import type { Key } from './i18n'
import { LockIcon, SteamIcon } from './icons'

export type Name = 'faceit' | 'steam'
type Choice = 'in' | 'out'
type Login = 'plain' | 'steam'

const KEY = (name: Name) => `site.${name}`

const read = (name: Name): Choice | null => {
  try {
    const v = localStorage.getItem(KEY(name))
    return v === 'in' || v === 'out' ? v : null
  } catch {
    return null
  }
}

const save = (name: Name, v: Choice) => {
  try {
    localStorage.setItem(KEY(name), v)
  } catch {
  }
}

export const siteChoice = (name: Name) => read(name)

export const setSiteChoice = (name: Name, v: Choice) => {
  save(name, v)
  syncDownloads()
}

let found = false
const PLACE = 'cs2v-site-place'

export function FoundLayer() {
  const stage = useRef<HTMLDivElement>(null)
  useLayoutEffect(() => {
    const el = stage.current
    if (!el) return
    found = true
    const anon = read('faceit') === 'out'
    const place = () => {
      const r = el.getBoundingClientRect()
      const d = devicePixelRatio
      send({ type: 'site', name: 'faceit', on: true, anon, x: Math.round(r.left * d), y: Math.round(r.top * d), w: Math.round(r.width * d), h: Math.round(r.height * d) })
    }
    place()
    const ro = new ResizeObserver(place)
    ro.observe(el)
    return () => {
      ro.disconnect()
      found = false
      send({ type: 'site', name: 'faceit', on: false, anon, x: 0, y: 0, w: 0, h: 0 })
      window.dispatchEvent(new Event(PLACE))
    }
  }, [])
  return <div ref={stage} className="site-found" />
}

export const syncDownloads = () => send({ type: 'downloads', steam: read('steam') === 'in', faceit: read('faceit') === 'in' })

const useRepeek = (r: Repeek | null) => {
  useEffect(() => {
    if (!r) send({ type: 'repeek' })
  }, [r])
}

function RepeekAsk(props: { browser: string }) {
  const { t } = useUi()
  return (
    <div className="modal">
      <div className="dialog close-dialog" role="dialog" aria-label={t('repeekAskTitle', { browser: props.browser })}>
        <h2>{t('repeekAskTitle', { browser: props.browser })}</h2>
        <p>{t('repeekAskText', { browser: props.browser })}</p>
        <div className="dialog-buttons">
          <button onClick={() => send({ type: 'repeek', on: false })}>{t('repeekNo')}</button>
          <button className="go" onClick={() => send({ type: 'repeek', on: true })} autoFocus>
            {t('repeekImport')}
          </button>
        </div>
      </div>
    </div>
  )
}

export function RepeekSetting(props: { repeek: Repeek | null }) {
  const { t } = useUi()
  const r = props.repeek
  useRepeek(r)
  const on = r?.choice === 'on'
  const ready = !!r && (!!r.browser || !!r.version)
  return (
    <section className="setting">
      <div className="setting-head">
        <h2>Repeek</h2>
        <p>{t('repeekText')}</p>
        <p>{!ready ? t('repeekNone') : on && r?.version ? t('repeekVersion', { version: r.version }) : t('repeekFound', { browser: r?.browser ?? '' })}</p>
      </div>
      <div className="choices" role="radiogroup" aria-label="Repeek">
        <button role="radio" aria-checked={on} disabled={!ready} className={`choice${on ? ' on' : ''}`} onClick={() => send({ type: 'repeek', on: true })}>
          {t('on')}
        </button>
        <button role="radio" aria-checked={!on} disabled={!ready} className={`choice${!on ? ' on' : ''}`} onClick={() => send({ type: 'repeek', on: false })}>
          {t('off')}
        </button>
      </div>
    </section>
  )
}

export function SitePage(props: { name: Name; map: string | null; steam: boolean; repeek: Repeek | null }) {
  const { name, map, steam, repeek } = props
  useRepeek(repeek)
  const [choice, setChoice] = useState<Choice | null>(() => read(name))
  const [login, setLogin] = useState<Login | null>(null)
  if (!choice)
    return (
      <SiteFirst
        name={name}
        map={map}
        steam={steam}
        onDone={(v, how) => {
          save(name, v)
          syncDownloads()
          setLogin(v === 'in' ? how ?? 'plain' : null)
          setChoice(v)
        }}
      />
    )
  return (
    <>
      <SiteView name={name} anon={choice === 'out'} login={login} />
      {name === 'faceit' && repeek && !repeek.choice && repeek.browser && <RepeekAsk browser={repeek.browser} />}
    </>
  )
}

function SiteView(props: { name: Name; anon: boolean; login: Login | null }) {
  const { name, anon, login } = props
  const { lang } = useUi()
  const stage = useRef<HTMLDivElement>(null)
  const ask = useRef(login)

  useLayoutEffect(() => {
    const el = stage.current
    if (!el) return
    const covered = () => !!document.querySelector('.modal')
    let hidden = false
    const place = () => {
      if (found) return
      if (covered()) {
        if (!hidden) send({ type: 'site', name, on: false, anon, x: 0, y: 0, w: 0, h: 0 })
        hidden = true
        return
      }
      hidden = false
      const r = el.getBoundingClientRect()
      const d = devicePixelRatio
      send({ type: 'site', name, on: true, anon, lang, login: ask.current ?? undefined, x: Math.round(r.left * d), y: Math.round(r.top * d), w: Math.round(r.width * d), h: Math.round(r.height * d) })
      ask.current = null
    }
    place()
    const ro = new ResizeObserver(place)
    ro.observe(el)
    const mo = new MutationObserver(() => {
      if (covered() !== hidden) place()
    })
    mo.observe(document.body, { childList: true, subtree: true })
    window.addEventListener('resize', place)
    window.addEventListener(PLACE, place)
    return () => {
      ro.disconnect()
      mo.disconnect()
      window.removeEventListener('resize', place)
      window.removeEventListener(PLACE, place)
      if (!found) send({ type: 'site', name, on: false, anon, x: 0, y: 0, w: 0, h: 0 })
    }
  }, [name, anon, lang])

  return (
    <main className="main site-main">
      <div ref={stage} className="site-stage" />
    </main>
  )
}

function SiteFirst(props: { name: Name; map: string | null; steam: boolean; onDone: (v: Choice, how?: Login) => void }) {
  const { t } = useUi()
  const { name, map, onDone } = props
  const steam = name === 'steam'
  const viaSteam = !steam && props.steam
  useEffect(() => {
    if (!steam) send({ type: 'steam_session' })
  }, [steam])
  const lines: Key[] = steam ? ['siteSteamLine1', 'siteSteamLine2'] : ['siteFaceitLine1', 'siteFaceitLine2', 'siteFaceitLine3', 'siteFaceitLine4']
  return (
    <main className="main site-main">
      <section className="rp-first-stage site-first">
        {map && <img className="rp-first-art" src={`https://cs2voice-maps.example/${map}.png`} alt="" />}
        <div className="rp-first-copy">
          <h1>{t(steam ? 'siteSteamTitle' : 'siteFaceitTitle')}</h1>
          <ul className="site-first-lines">
            {lines.map(k => (
              <li key={k}>{t(k)}</li>
            ))}
            {viaSteam && <li className="site-first-hint">{t('siteFaceitSteamHint')}</li>}
          </ul>
          <div className="rp-first-go">
            {viaSteam ? (
              <>
                <button className="rp-first-keep" onClick={() => onDone('in', 'steam')} autoFocus>
                  <SteamIcon size={18} />
                  {t('siteSignInSteam')}
                </button>
                <button className="ghost" onClick={() => onDone('in', 'plain')}>
                  {t('siteSignInOther')}
                </button>
              </>
            ) : (
              <button className="rp-first-keep" onClick={() => onDone('in', 'plain')} autoFocus>
                {t('siteSignIn')}
              </button>
            )}
            <button className="ghost" onClick={() => onDone('out')}>
              {t('siteOpen', { name: steam ? 'Steam' : 'FACEIT' })}
            </button>
          </div>
          <div className="site-first-safe">
            <LockIcon />
            <div>
              <strong>{t('siteNoServer')}</strong>
              <span>{t(steam ? 'siteSteamNote' : 'siteFaceitNote')}</span>
            </div>
          </div>
        </div>
      </section>
    </main>
  )
}
