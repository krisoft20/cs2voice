import { bootUser, warmPanel } from './net'
import { hooks, st } from './state'

export function take(me: any) {
  const p = me && (me.payload || me)
  const cs2 = p && p.games && p.games.cs2
  const elo = cs2 && (cs2.faceit_elo || cs2.faceitElo)
  if (!elo) return
  const id = p.id || p.guid
  if (st.data && st.data.id === id && st.data.elo !== Number(elo)) st.moreAt = 0
  st.data = { id, elo: Number(elo), level: Number(cs2.skill_level || cs2.skillLevel), region: cs2.region, country: (p.country || '').toUpperCase() }
  st.seen = Date.now()
  performance.mark('cs2v-data')
  try { localStorage.setItem('cs2v.me', JSON.stringify({ id, region: cs2.region })) } catch {}
  bootUser(id, cs2.region)
  warmPanel(id)
  hooks.changed()
}
