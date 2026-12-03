import { createRenderer } from "./renderer.js"
import { captureScene, loadFont, transfer } from "./wasm.js"
import { loadThreadedModule } from "./threads.js"
import { selectedFiles } from "./files.js"
import { clipboardBytes, deliverClipboardImage } from "./clipboard.js"
import { deliverPaths } from "./fileprompt.js"

const encoder = new TextEncoder(), decoder = new TextDecoder()
const lifetime = new AbortController()
const intervals = new Map()
const directory = selectedFiles()
let canvas, module, renderer, frame, display, draft, reduced, dark, visible, primary, blurSupported, active = false
let started = false, stopped = false, pending = 0, drawn = false, domClipboard = false

function send(name, ...args) { self.postMessage({ type: "host", name, args }) }

function stop(error) {
  if (stopped) return
  stopped = true
  lifetime.abort()
  if (pending) cancelAnimationFrame(pending)
  for (const handle of intervals.values()) clearTimeout(handle)
  intervals.clear()
  try {
    if (started && !error) module.destroy()
  } finally {
    renderer?.destroy()
    self.postMessage(error ? { type: "error", message: error.message } : { type: "stopped" })
  }
}

function rawString(address) {
  if (!address) return new Uint8Array()
  const bytes = new Uint8Array(module.memory.buffer)
  return bytes.subarray(address, bytes.indexOf(0, address))
}

function readText(address) { return decoder.decode(rawString(address).slice()) }

function withText(text, receive) {
  const bytes = text ? encoder.encode(text.replaceAll("\0", "\ufffd") + "\0") : null
  return transfer(module, bytes, receive)
}

function schedule() {
  if (!pending && started && visible && !stopped) pending = requestAnimationFrame(draw)
}

function draw() {
  pending = 0
  const { width, height, scale } = frame
  if (!visible || width <= 0 || height <= 0) return
  try {
    const pixelsWide = Math.max(1, Math.round(width * scale))
    const pixelsHigh = Math.max(1, Math.round(height * scale))
    if (canvas.width !== pixelsWide) canvas.width = pixelsWide
    if (canvas.height !== pixelsHigh) canvas.height = pixelsHigh
    const scene = captureScene(module, width, height, scale)
    if (!scene) return
    renderer.render(scene, width, height)
    if (!drawn) {
      drawn = true
      self.postMessage({ type: "frame" })
    }
  } catch (error) { stop(error) }
}

const host = {
  paths_start: (request, multiple) => send("paths_start", request, multiple),
  paths_cancel: request => send("paths_cancel", request),
  now: () => performance.now() / 1000,
  redraw: schedule,
  wake: () => queueMicrotask(() => { if (!stopped) module.work_ready() }),
  quit: () => queueMicrotask(() => stop()),
  display: address => new Float32Array(module.memory.buffer, address, 9).set(display),
  primary: () => primary,
  title: address => send("title", readText(address)),
  background(opaque, blurred) {
    renderer.setOpaque(opaque)
    send("background", opaque, blurred)
  },
  blur_supported: () => Number(blurSupported),
  clipboard: address => { if (!domClipboard) send("clipboard", readText(address)) },
  clipboard_image(request, address, length) {
    const bytes = clipboardBytes(module, address, length)
    self.postMessage({ type: "host", name: "clipboard_image_data", args: [request, bytes] },
      bytes ? [bytes] : [])
  },
  open_url(address) { send("open_url", readText(address)); return 1 },
  show: () => send("show"),
  cursor: cursor => send("cursor", cursor),
  ime: active => send("ime", active),
  ime_anchor(x, y, h, text, start, end) {
    const bytes = rawString(text)
    const first = Math.max(0, Math.min(start, end))
    const last = Math.max(0, Math.max(start, end))
    send("ime_anchor", x, y, h, decoder.decode(bytes.slice(first, last)))
  },
  access_begin() { draft = [] },
  access_add(id, parent, role, label, value, x, y, w, h, focused, focusable, disabled) {
    draft.push([readText(id), readText(parent), role, readText(label), readText(value),
      x, y, w, h, focused, focusable, disabled])
  },
  access_end() { send("access", draft) },
  timer(id, seconds) {
    const due = performance.now() + seconds * 1000
    const tick = () => {
      intervals.delete(id)
      if (stopped) return
      const remaining = due - performance.now()
      if (remaining > 0) intervals.set(id, setTimeout(tick, Math.min(Math.ceil(remaining), 2147483647)))
      else {
        try { module.timer(id) } catch (error) { stop(error) }
      }
    }
    intervals.set(id, setTimeout(tick, Math.min(Math.ceil(seconds * 1000), 2147483647)))
  },
}

async function start(config) {
  ({ canvas, frame, display, primary, visible, reduced, dark, blurSupported } = config)
  const imports = {}
  for (const [name, reply] of Object.entries(config.imports)) {
    imports[name] = (...args) => { send(name, ...args); return reply }
  }
  module = await loadThreadedModule(config.wasm, { ...imports, ...host }, directory, lifetime.signal)
  for (const url of config.fonts) await loadFont(module, url, lifetime.signal)
  renderer = await createRenderer(canvas, config.shader)
  module.subpixel_available(Number(renderer.supportsSubpixel))
  if (stopped) { renderer.destroy(); return }
  renderer.lost.then(info => {
    if (info.reason !== "destroyed") stop(new Error(info.message || "WebGPU device lost"))
  })
  started = true
  module.system_appearance(Number(dark))
  if (module.start(Number(reduced))) throw new Error("Moxy could not open its browser window")
  if (!visible) module.event(19, 0, 0, 0, 0, 0, 0, 0)
  if (active) module.event(10, 0, 0, 0, 0, 0, -1, 0)
  schedule()
}

self.onmessage = async ({ data }) => {
  try {
    if (data.type === "stop") { stop(); return }
    if (stopped) return
    if (data.type === "start") { await start(data); return }
    if (data.type === "size") {
      frame = data.frame
      display = data.display
      if (started) module.display_changed()
      schedule()
    } else if (data.type === "event") {
      const [kind, x, y, dx, dy, key, mods] = data.args
      if (kind === 19) visible = key !== 0
      if (kind === 9 || kind === 10) active = kind === 10
      if (started) {
        domClipboard = !!data.domClipboard
        try { withText(data.text, p => module.event(kind, x, y, dx, dy, key, mods, p)) }
        finally { domClipboard = false }
      }
      if (kind === 19) schedule()
    } else if (data.type === "motion") {
      reduced = data.value
      if (started) module.reduce_motion(Number(reduced))
    } else if (data.type === "appearance") {
      dark = data.dark
      if (started) module.system_appearance(Number(dark))
    } else if (started && data.type === "action") {
      withText(data.id, address => module.access(address, data.command, 0))
    } else if (started && data.type === "paths") {
      deliverPaths(module, directory, data.selection)
    } else if (started && data.type === "imageClipboard") {
      deliverClipboardImage(module, data.result)
    } else if (started && data.type === "call") {
      withText(data.text, p => module[data.name](data.id, p))
    } else if (started && data.type === "wake") {
      module.work_ready()
    }
  } catch (error) { stop(error) }
}
