import { take } from './me'
import { decorateLive, initLive, lookForMatch } from './live'
import { initNet } from './net'
import { changed, initRail, mount } from './rail'
import { decorate, initRoom } from './room'
import { hooks } from './state'

if (!window.__cs2v && location.host === 'www.faceit.com') {
  window.__cs2v = true
  hooks.session = take
  hooks.changed = () => {
    changed()
    decorate()
    lookForMatch()
  }
  initNet()
  initRail()
  initLive()
  initRoom()
  let queued = false
  new MutationObserver(() => {
    if (queued) return
    queued = true
    requestAnimationFrame(() => {
      queued = false
      mount()
      decorate()
      decorateLive()
    })
  }).observe(document, { childList: true, subtree: true })
  mount()
  decorate()
  decorateLive()
}
