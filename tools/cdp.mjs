import fs from 'fs'

let args = process.argv.slice(2)
let port = '9333'
if (args[0] === '--port') { port = args[1]; args = args.slice(2) }
if (!args.length) {
  console.log(`usage: node tools/cdp.mjs [--port 9333] <command> [; <command> ...]
  pages
  eval <page> <expression>
  evalfile <page> <file.js>
  click <page> <selector | text=label | @x,y>
  wait <page> <expression> [ms]
  shot <page> <file.png>
  key <page> <Escape | Enter | Tab>
<page> is part of the url: cs2voice.example (app ui), faceit.com, steamcommunity.com`)
  process.exit(0)
}

async function connect(match) {
  const list = await (await fetch(`http://127.0.0.1:${port}/json`)).json()
  const t = list.find(t => t.type === 'page' && t.url.includes(match))
  if (!t) throw new Error(`no page matching ${match}: ` + list.filter(t => t.type === 'page').map(t => t.url).join(', '))
  const ws = new WebSocket(t.webSocketDebuggerUrl)
  await new Promise((ok, fail) => { ws.onopen = ok; ws.onerror = fail })
  let id = 0
  const pending = new Map()
  ws.onmessage = e => {
    const m = JSON.parse(e.data)
    if (m.id && pending.has(m.id)) { pending.get(m.id)(m); pending.delete(m.id) }
  }
  const call = (method, params = {}) => new Promise((ok, fail) => {
    const my = ++id
    pending.set(my, m => m.error ? fail(new Error(m.error.message)) : ok(m.result))
    ws.send(JSON.stringify({ id: my, method, params }))
  })
  const evaluate = async expression => {
    const r = await call('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true })
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text)
    return r.result.value
  }
  return { call, evaluate, close: () => ws.close() }
}

const sleep = ms => new Promise(r => setTimeout(r, ms))

const locate = target => `(() => {
  const t = ${JSON.stringify(target)}
  let el = null
  if (t.startsWith('text=')) {
    const want = t.slice(5).trim()
    const all = [...document.querySelectorAll('button, a, [role=button], [role=tab], [aria-label], span, div')]
    el = all.find(e => e.getAttribute('aria-label') === want) ||
      all.find(e => [...e.childNodes].some(n => n.nodeType === 3 && n.textContent.trim() === want))
  } else el = document.querySelector(t)
  if (!el) return null
  el.scrollIntoView({ block: 'nearest', inline: 'nearest' })
  const r = el.getBoundingClientRect()
  return { x: r.left + r.width / 2, y: r.top + r.height / 2, w: r.width, h: r.height }
})()`

async function run([cmd, ...rest]) {
  if (cmd === 'pages') {
    const list = await (await fetch(`http://127.0.0.1:${port}/json`)).json()
    for (const t of list) console.log(t.type.padEnd(8), t.url)
    return
  }
  const [match, ...more] = rest
  const page = await connect(match)
  try {
    if (cmd === 'eval' || cmd === 'evalfile') {
      const v = await page.evaluate(cmd === 'eval' ? more.join(' ') : fs.readFileSync(more[0], 'utf8'))
      console.log(typeof v === 'string' ? v : JSON.stringify(v, null, 1))
    } else if (cmd === 'click') {
      const xy = more.join(' ').match(/^@(\d+),(\d+)$/)
      const at = xy ? { x: Number(xy[1]), y: Number(xy[2]), w: 1 } : await page.evaluate(locate(more.join(' ')))
      if (!at || !at.w) throw new Error('not found or not visible: ' + more.join(' '))
      await page.call('Input.dispatchMouseEvent', { type: 'mouseMoved', x: at.x, y: at.y })
      for (const type of ['mousePressed', 'mouseReleased'])
        await page.call('Input.dispatchMouseEvent', { type, x: at.x, y: at.y, button: 'left', clickCount: 1 })
      console.log('clicked', more.join(' '), Math.round(at.x), Math.round(at.y))
    } else if (cmd === 'wait') {
      const [expr, ms = '15000'] = more
      const end = Date.now() + Number(ms)
      for (;;) {
        const v = await page.evaluate(expr).catch(() => null)
        if (v) { console.log('ready', JSON.stringify(v)); break }
        if (Date.now() > end) throw new Error('timed out waiting for ' + expr)
        await sleep(250)
      }
    } else if (cmd === 'shot') {
      const s = await page.call('Page.captureScreenshot', { format: 'png' })
      fs.writeFileSync(more[0], Buffer.from(s.data, 'base64'))
      console.log('saved', more[0])
    } else if (cmd === 'key') {
      const key = more[0]
      for (const type of ['keyDown', 'keyUp']) await page.call('Input.dispatchKeyEvent', { type, key, code: key, windowsVirtualKeyCode: { Escape: 27, Enter: 13, Tab: 9 }[key] || 0 })
      console.log('pressed', key)
    } else throw new Error('unknown command ' + cmd)
  } finally {
    page.close()
  }
}

const chain = []
for (const a of args) a === ';' ? chain.push([]) : (chain.length ? chain[chain.length - 1] : chain[chain.push([]) - 1]).push(a)
for (const [i, c] of chain.entries()) {
  if (i) await sleep(400)
  await run(c)
}
