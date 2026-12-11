export const get = async (url: string) => {
  const r = await fetch(url, { credentials: 'include' })
  if (!r.ok) throw new Error(String(r.status))
  return r.json()
}
