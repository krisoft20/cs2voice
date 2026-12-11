import { OLD_CACHE, SESSION_URL } from './contract'
import { decorateLive, initLive, lookForMatch } from './live'
import { get } from './net'
import { report } from './report'
import { st } from './state'

if (!window.__cs2v && location.host === 'www.faceit.com') {
  window.__cs2v = true
  try {
    for (const k of Object.keys(localStorage)) if (k.startsWith(OLD_CACHE)) localStorage.removeItem(k)
  } catch {}
  initLive()
  get(SESSION_URL).then(me => {
    const p = me && (me.payload || me)
    st.id = (p && (p.id || p.guid)) || ''
    if (st.id) lookForMatch()
  }).catch(() => report('session request failed'))
  let queued = false
  new MutationObserver(() => {
    if (queued) return
    queued = true
    requestAnimationFrame(() => {
      queued = false
      decorateLive()
    })
  }).observe(document, { childList: true, subtree: true })
  decorateLive()
}
