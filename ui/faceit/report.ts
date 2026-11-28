const sent = new Set<string>()

export function post(msg: string) {
  try { window.chrome.webview.postMessage(msg) } catch {}
}

export function report(what: string) {
  if (sent.has(what)) return
  sent.add(what)
  post('cs2v:' + what)
}
