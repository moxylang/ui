import { createRenderer } from "./renderer.js"
import { captureScene, loadFont, loadModule } from "./wasm.js"
import { supportsThreads, workerGroup } from "./threads.js"
import { selectedFiles } from "./files.js"
import { deliverPaths, pathPicker } from "./fileprompt.js"
import { clipboardBytes, deliverClipboardImage, requestClipboardImage } from "./clipboard.js"

const MOVE = 1, LEAVE = 2, DOWN = 3, UP = 4, SCROLL = 5, KEY = 6, TEXT = 7
const BLUR = 9, FOCUS = 10, MARK = 11, VISIBILITY = 19
const KEY_RELEASE = 21, MODIFIERS_CHANGED = 22
const keyCodes = {
  KeyA: 0, KeyS: 1, KeyD: 2, KeyF: 3, KeyH: 4, KeyG: 5, KeyZ: 6, KeyX: 7,
  KeyC: 8, KeyV: 9, KeyB: 11, KeyQ: 12, KeyW: 13, KeyE: 14, KeyR: 15,
  KeyY: 16, KeyT: 17, Digit1: 18, Digit2: 19, Digit3: 20, Digit4: 21, Digit6: 22,
  Digit5: 23, Equal: 24, Digit9: 25, Digit7: 26, Minus: 27, Digit8: 28, Digit0: 29,
  BracketRight: 30, KeyO: 31, KeyU: 32, BracketLeft: 33, KeyI: 34, KeyP: 35,
  Enter: 36, NumpadEnter: 36, KeyL: 37, KeyJ: 38, Quote: 39, KeyK: 40, Semicolon: 41,
  Backslash: 42, Comma: 43, Slash: 44, KeyN: 45, KeyM: 46, Period: 47, Tab: 48,
  Space: 49, Backquote: 50, Backspace: 51, Escape: 53, F5: 96, F6: 97, F7: 98,
  F3: 99, F8: 100, F9: 101, F11: 103, F10: 109, F12: 111, Home: 115, PageUp: 116,
  Delete: 117, F4: 118, End: 119, F2: 120, PageDown: 121, F1: 122,
  ArrowLeft: 123, ArrowRight: 124, ArrowDown: 125, ArrowUp: 126,
}
const roles = [null, null, "button", "checkbox", "slider", "textbox", "img", "textbox", "dialog"]
const cursors = [
  "default", "pointer", "text", "crosshair", "grab", "grabbing",
  "w-resize", "e-resize", "ew-resize", "n-resize", "s-resize", "ns-resize",
  "nwse-resize", "nesw-resize", "col-resize", "row-resize",
  "vertical-text", "not-allowed", "alias", "copy", "context-menu", "none",
]
const modifiers = event => Number(event.shiftKey) | (Number(event.ctrlKey) << 1) |
  (Number(event.altKey) << 2) | (Number(event.metaKey) << 3)

export async function mountWindow(canvas, {
  wasm, threadedWasm, shader, fonts, imports, workerImports = {}, onModule, onFrame, onClose, onError,
}) {
  const parent = canvas.parentElement
  const priorCursor = [canvas.style.getPropertyValue("cursor"), canvas.style.getPropertyPriority("cursor")]
  canvas.style.cursor = cursors[0]
  const textProxy = document.createElement("textarea")
  textProxy.tabIndex = -1
  textProxy.setAttribute("aria-label", "Moxy text input")
  textProxy.autocomplete = "off"
  textProxy.style.cssText = "position:absolute;width:1px;opacity:0;padding:0;border:0;pointer-events:none;resize:none"
  const semantics = document.createElement("div")
  semantics.style.cssText = "position:absolute;inset:0;opacity:0;pointer-events:none;overflow:hidden"
  const nodes = new Map()
  const intervals = new Map()
  const lifetime = new AbortController()
  const reduced = matchMedia("(prefers-reduced-motion: reduce)")
  const dark = matchMedia("(prefers-color-scheme: dark)")
  const reducedTransparency = matchMedia("(prefers-reduced-transparency: reduce)")
  const blurSupported = globalThis.CSS?.supports?.("backdrop-filter", "blur(12px)") ?? false
  const mac = /mac/i.test(navigator.userAgentData?.platform || navigator.platform)
  const decoder = new TextDecoder()
  const encoder = new TextEncoder()
  const resize = new ResizeObserver(resized)
  let module, renderer, group, draft, pending = 0, closeTimer = 0
  let directory = selectedFiles()
  let started = false, closed = false, focused = false, editable = false, composing = false
  let clipboardEvent = null
  let clipboardSelection = ""
  let dialogFocus = null
  let priorBackdrop
  const picker = pathPicker(parent, selection => {
    if (closed) return
    try {
      if (group) group.post({ type: "paths", selection }, selection.files?.map(([, bytes]) => bytes))
      else deliverPaths(module, directory, selection)
    } catch (error) { stop(error) }
  })

  function listen(target, type, handler, options) {
    target.addEventListener(type, handler, { ...options, signal: lifetime.signal })
  }

  function readText(address) {
    if (typeof address === "string") return address
    if (!address) return ""
    const memory = new Uint8Array(module.memory.buffer)
    return decoder.decode(memory.subarray(address, memory.indexOf(0, address)))
  }

  function withText(text, callback) {
    if (!text) return callback(0)
    const bytes = encoder.encode(text.replaceAll("\0", "\ufffd") + "\0")
    const address = module.allocate(bytes.length)
    if (!address) throw new Error("Could not allocate Moxy input")
    try {
      new Uint8Array(module.memory.buffer, address, bytes.length).set(bytes)
      return callback(address)
    } finally {
      module.release(address)
    }
  }

  function dispatch(kind, { x = 0, y = 0, dx = 0, dy = 0, key = 0, mods = 0, text, domClipboard } = {}) {
    if (!started || closed) return 0
    if (group) {
      group.post({ type: "event", args: [kind, x, y, dx, dy, key, mods], text, domClipboard })
      // Text and composition still come from the DOM input proxy.
      return kind === SCROLL || kind === TEXT || (kind === KEY && (!editable || (mods & 10) !== 0 ||
        ["Tab", "Enter", "Backspace", "Delete", "Escape", "Home", "End", "PageUp", "PageDown"].includes(text) ||
        text?.startsWith("Arrow"))) ? 1 : 0
    }
    return withText(text, address => module.event(kind, x, y, dx, dy, key, mods, address))
  }

  function action(id, command) {
    if (!started || closed) return
    if (group) group.post({ type: "action", id, command })
    else withText(id, address => module.access(address, command, 0))
  }

  function publish() {
    let dialog = null, selected = null
    for (const [id, node] of nodes) {
      if (draft.has(id)) continue
      node.remove()
      nodes.delete(id)
    }
    for (const [id, item] of draft) {
      const container = item.parent ? nodes.get(item.parent) : semantics
      if (!container) continue
      let node = nodes.get(id)
      if (!node) {
        node = document.createElement("div")
        node.dataset.moxyId = id
        node.onclick = () => {
          if (node.matches('[role="checkbox"], [role="button"]') && node.ariaDisabled !== "true") {
            action(id, 0)
          }
        }
        node.onfocus = () => {
          if (node.hasAttribute("data-dialog-control") && !node.hasAttribute("data-focused")) action(id, 2)
        }
        nodes.set(id, node)
      }
      if (node.parentElement !== container) container.append(node)
      const role = roles[item.role]
      if (role) {
        node.setAttribute("role", role)
        node.setAttribute("aria-label", item.label)
      } else {
        node.removeAttribute("role")
        node.removeAttribute("aria-label")
      }
      const modal = role === "dialog"
      const dialogControl = !!item.parent && !!item.focusable && !item.disabled
      if (modal) {
        dialog = node
        node.setAttribute("aria-modal", "true")
        if (item.value) node.setAttribute("aria-description", item.value)
        else node.removeAttribute("aria-description")
      } else {
        node.removeAttribute("aria-modal")
        node.removeAttribute("aria-description")
        node.textContent = role === "textbox" ? item.value : role ? "" : item.label
      }
      if (modal || dialogControl) node.tabIndex = -1
      else node.removeAttribute("tabindex")
      node.toggleAttribute("data-dialog-control", dialogControl)
      if (dialogControl && item.focused) selected = node
      node.ariaDisabled = role && item.disabled ? "true" : null
      node.toggleAttribute("data-focused", !!item.focused)
      const origin = draft.get(item.parent)
      const left = item.x - (origin?.x || 0), top = item.y - (origin?.y || 0)
      node.style.cssText = `position:absolute;left:${left}px;top:${top}px;width:${item.w}px;height:${item.h}px`
      if (role === "checkbox") node.setAttribute("aria-checked", item.value === "1" ? "true" : "false")
      else node.removeAttribute("aria-checked")
      if (role === "slider") {
        node.setAttribute("aria-valuemin", "0")
        node.setAttribute("aria-valuemax", "1")
        node.setAttribute("aria-valuenow", item.value)
      } else {
        for (const attribute of ["aria-valuemin", "aria-valuemax", "aria-valuenow"]) node.removeAttribute(attribute)
      }
      if (item.focused && role === "textbox") textProxy.setAttribute("aria-label", item.label)
    }
    const hadDialog = !!dialogFocus
    dialogFocus = selected || dialog
    if (hadDialog || dialogFocus) focusInput()
  }

  function focusInput() {
    if (closed || !focused) return
    const target = dialogFocus || (editable ? textProxy : canvas)
    if (document.activeElement !== target) target.focus({ preventScroll: true })
  }

  function setInputFocus() {
    queueMicrotask(focusInput)
  }

  function schedule() {
    if (!group && !pending && started && !closed && !document.hidden) pending = requestAnimationFrame(draw)
  }

  function frameSize() {
    const { width, height } = canvas.getBoundingClientRect()
    return { width, height, scale: devicePixelRatio || 1 }
  }

  function displayMetrics() {
    const { width, height, availLeft, availTop, availWidth, availHeight } = screen
    return [0, 0, width, height, availLeft || 0, availTop || 0, availWidth, availHeight, devicePixelRatio || 1]
  }

  function resized() {
    if (closed) return
    if (group && started) group.post({ type: "size", frame: frameSize(), display: displayMetrics() })
    else schedule()
  }

  function draw() {
    pending = 0
    const { width, height } = canvas.getBoundingClientRect()
    if (width <= 0 || height <= 0) return
    const scale = devicePixelRatio || 1
    const pixelsWide = Math.max(1, Math.round(width * scale))
    const pixelsHigh = Math.max(1, Math.round(height * scale))
    if (canvas.width !== pixelsWide) canvas.width = pixelsWide
    if (canvas.height !== pixelsHigh) canvas.height = pixelsHigh
    try {
      const scene = captureScene(module, width, height, scale)
      if (!scene) return
      renderer.render(scene, width, height)
      onFrame?.()
    } catch (error) {
      stop(error)
    }
  }

  function setBackdrop(blurred) {
    const style = canvas.style
    if (!blurred) {
      if (!priorBackdrop) return
      for (const declaration of priorBackdrop) style.setProperty(...declaration)
      priorBackdrop = undefined
      return
    }
    priorBackdrop ??= ["backdrop-filter", "background-color"].map(name =>
      [name, style.getPropertyValue(name), style.getPropertyPriority(name)])
    style.setProperty("backdrop-filter", reducedTransparency.matches ? "none" : "blur(12px)")
    if (reducedTransparency.matches) style.setProperty("background-color", "Canvas")
    else style.setProperty(...priorBackdrop[1])
  }

  function stop(error) {
    if (closed) return
    closed = true
    lifetime.abort()
    picker.close()
    resize.disconnect()
    if (pending) cancelAnimationFrame(pending)
    for (const handle of intervals.values()) clearTimeout(handle)
    intervals.clear()
    try {
      if (group) {
        if (error) group.close()
        else {
          group.post({ type: "stop" })
          closeTimer = setTimeout(() => group.close(), 1000)
        }
      } else if (started) module.destroy()
    } finally {
      setBackdrop(false)
      canvas.style.setProperty("cursor", ...priorCursor)
      renderer?.destroy()
      renderer = null
      module = null
      directory = null
      textProxy.remove()
      semantics.remove()
      nodes.clear()
      if (error) onError?.(error)
      else onClose?.()
    }
  }

  async function imageClipboard(request, bytes) {
    const result = await requestClipboardImage(request, bytes)
    if (closed) return
    if (group) group.post({ type: "imageClipboard", result }, result.bytes ? [result.bytes] : [])
    else deliverClipboardImage(module, result)
  }

  const host = {
    paths_start: picker.open,
    paths_cancel: picker.cancel,
    now: () => performance.now() / 1000,
    redraw: schedule,
    wake: () => queueMicrotask(() => { if (!closed) module.work_ready() }),
    quit: () => queueMicrotask(() => stop()),
    title: address => { document.title = readText(address) },
    background(opaque, blurred) {
      renderer?.setOpaque(opaque)
      setBackdrop(blurred)
    },
    blur_supported: () => Number(blurSupported),
    show: () => queueMicrotask(() => { if (!closed) canvas.focus({ preventScroll: true }) }),
    cursor: cursor => { if (!closed) canvas.style.cursor = cursors[cursor] || "default" },
    timer(id, seconds) {
      const due = performance.now() + seconds * 1000
      const tick = () => {
        intervals.delete(id)
        if (closed) return
        const left = due - performance.now()
        if (left > 0) intervals.set(id, setTimeout(tick, Math.min(Math.ceil(left), 2147483647)))
        else module.timer(id)
      }
      intervals.set(id, setTimeout(tick, Math.min(Math.ceil(seconds * 1000), 2147483647)))
    },
    clipboard(address) {
      const text = readText(address)
      if (clipboardEvent) clipboardEvent.clipboardData?.setData("text/plain", text)
      else navigator.clipboard?.writeText(text).catch(() => {})
    },
    clipboard_image(request, address, length) {
      imageClipboard(request, clipboardBytes(module, address, length))
    },
    ime(active) {
      editable = !!active
      clipboardSelection = ""
      if (!editable && composing) { composing = false; textProxy.value = "" }
      setInputFocus()
    },
    ime_anchor(x, y, height, selection) {
      textProxy.style.left = `${x}px`
      textProxy.style.top = `${y}px`
      textProxy.style.height = `${Math.max(1, height)}px`
      if (typeof selection === "string") clipboardSelection = selection
    },
    primary: () => mac ? 8 : 2,
    open_url(address) {
      let url
      try { url = new URL(readText(address)) } catch { return 0 }
      if (!["http:", "https:", "mailto:"].includes(url.protocol)) return 0
      const link = document.createElement("a")
      link.href = url.href
      link.target = "_blank"
      link.rel = "noopener noreferrer"
      link.click()
      return 1
    },
    display(address) {
      new Float32Array(module.memory.buffer, address, 9).set(displayMetrics())
    },
    access_begin: () => { draft = new Map() },
    access_add(id, parent, role, label, value, x, y, w, h, focused, focusable, disabled) {
      draft.set(readText(id), { parent: readText(parent), role, label: readText(label),
        value: readText(value), x, y, w, h, focused, focusable, disabled })
    },
    access_end: publish,
  }

  function workerMessage(data) {
    if (data.type === "stopped") {
      clearTimeout(closeTimer)
      group.close()
      if (!closed) {
        group = null
        started = false
        stop()
      }
    } else if (!closed && data.type === "frame") onFrame?.()
    else if (!closed && data.type === "host") {
      if (data.name === "access") {
        host.access_begin()
        for (const node of data.args[0]) host.access_add(...node)
        host.access_end()
      } else if (data.name === "background") host.background(...data.args)
      else if (Object.hasOwn(imports || {}, data.name)) imports[data.name](...data.args)
      else if (data.name === "clipboard_image_data") imageClipboard(...data.args)
      else if (Object.hasOwn(host, data.name)) host[data.name](...data.args)
    }
  }

  function pointer(kind, event, key, dx = 0, dy = 0) {
    const rect = canvas.getBoundingClientRect()
    return dispatch(kind, { x: event.clientX - rect.left, y: event.clientY - rect.top,
      key, dx, dy, mods: modifiers(event) })
  }

  function syncModifiers(event) {
    if (!focused) return
    const flags = modifiers(event) | (event.getModifierState("CapsLock") ? 16 : 0) |
      (event.getModifierState("Fn") ? 32 : 0)
    dispatch(MODIFIERS_CHANGED, { mods: flags })
  }

  function checkFocus() {
    if (closed) return
    const active = document.activeElement
    const next = document.hasFocus() && (active === canvas || active === textProxy || semantics.contains(active))
    if (focused === next) return
    focused = next
    dispatch(next ? FOCUS : BLUR, { mods: next ? -1 : 0 })
    if (next && active === canvas && (editable || dialogFocus)) setInputFocus()
  }

  try {
    if (threadedWasm && supportsThreads() && canvas.transferControlToOffscreen) {
      group = workerGroup(new URL("./windowworker.js", import.meta.url).href, workerMessage, stop)
    } else {
      module = await loadModule(wasm, { ...imports, ...host }, lifetime.signal, directory)
      onModule?.(module)
      for (const url of fonts) await loadFont(module, url, lifetime.signal)
      renderer = await createRenderer(canvas, shader)
      module.subpixel_available(Number(renderer.supportsSubpixel))
      renderer.lost.then(info => {
        if (info.reason !== "destroyed") stop(new Error(info.message || "WebGPU device lost"))
      })
    }
    parent.append(semantics, textProxy)
    listen(parent, "focusin", checkFocus)
    listen(parent, "focusout", () => queueMicrotask(checkFocus))
    listen(window, "focus", checkFocus)
    listen(window, "blur", () => queueMicrotask(checkFocus))
    listen(canvas, "pointerdown", event => {
      if (!event.isPrimary) return
      if (!focused) canvas.focus({ preventScroll: true })
      syncModifiers(event)
      canvas.setPointerCapture(event.pointerId)
      pointer(DOWN, event, event.button === 0 ? 1 : event.button === 2 ? 2 : 3)
      event.preventDefault()
    })
    listen(canvas, "pointerup", event => {
      if (event.isPrimary) pointer(UP, event, event.button === 0 ? 1 : event.button === 2 ? 2 : 3)
    })
    listen(canvas, "pointermove", event => {
      if (event.isPrimary) pointer(MOVE, event, (event.buttons & 1) ? 1 : (event.buttons & 2) ? 2 : 0)
    })
    listen(canvas, "pointerleave", event => pointer(LEAVE, event, 0))
    listen(canvas, "pointercancel", event => {
      dispatch(BLUR)
      pointer(LEAVE, event, 0)
      if (focused) {
        dispatch(FOCUS, { mods: -1 })
        syncModifiers(event)
      }
    })
    listen(canvas, "wheel", event => {
      const unit = event.deltaMode === 1 ? 16 : event.deltaMode === 2 ? canvas.clientHeight : 1
      if (pointer(SCROLL, event, 0, -event.deltaX * unit, -event.deltaY * unit)) event.preventDefault()
    }, { passive: false })
    listen(parent, "keydown", event => {
      syncModifiers(event)
      if (event.isComposing || composing || !focused) return
      if (editable && (mac ? event.metaKey : event.ctrlKey) && ["KeyC", "KeyV", "KeyX"].includes(event.code)) return
      const key = keyCodes[event.code]
      if (key !== undefined && dispatch(KEY, { key, mods: modifiers(event), dx: Number(event.repeat), text: event.key })) {
        event.preventDefault()
      }
    })
    listen(parent, "keyup", event => {
      syncModifiers(event)
      if (event.isComposing || composing || !focused) return
      const key = keyCodes[event.code]
      if (key !== undefined && dispatch(KEY_RELEASE, { key, mods: modifiers(event), text: event.key })) {
        event.preventDefault()
      }
    })
    for (const [type, key] of [["copy", keyCodes.KeyC], ["cut", keyCodes.KeyX]]) {
      listen(parent, type, event => {
        if (!editable) return
        if (group) {
          event.clipboardData?.setData("text/plain", clipboardSelection)
          event.preventDefault()
          dispatch(KEY, { key, mods: host.primary(), domClipboard: true })
          return
        }
        clipboardEvent = event
        try {
          if (dispatch(KEY, { key, mods: host.primary() })) event.preventDefault()
        } finally { clipboardEvent = null }
      })
    }
    listen(parent, "paste", event => {
      if (editable && dispatch(TEXT, { text: event.clipboardData?.getData("text/plain") })) event.preventDefault()
    })
    listen(textProxy, "beforeinput", event => {
      if (composing || event.isComposing) return
      if (event.inputType === "insertText" || event.inputType === "insertReplacementText") {
        dispatch(TEXT, { text: event.data })
        event.preventDefault()
      }
    })
    listen(textProxy, "input", () => { if (!composing) textProxy.value = "" })
    listen(textProxy, "compositionstart", () => { composing = true })
    listen(textProxy, "compositionupdate", event => dispatch(MARK, { text: event.data, key: -1, mods: -1 }))
    listen(textProxy, "compositionend", event => {
      composing = false
      dispatch(event.data ? TEXT : MARK, { text: event.data, key: -1, mods: -1 })
      textProxy.value = ""
    })
    listen(reduced, "change", () => {
      if (group) group.post({ type: "motion", value: reduced.matches })
      else module.reduce_motion(Number(reduced.matches))
    })
    listen(dark, "change", () => {
      if (group) group.post({ type: "appearance", dark: dark.matches })
      else module.system_appearance(Number(dark.matches))
    })
    listen(reducedTransparency, "change", () => { if (priorBackdrop) setBackdrop(true) })
    listen(document, "visibilitychange", () => {
      dispatch(VISIBILITY, { key: Number(!document.hidden) })
      if (!document.hidden) schedule()
    })
    listen(window, "resize", () => {
      if (started && !closed && !group) module.display_changed()
      resized()
    })
    listen(window, "pagehide", event => { if (!event.persisted) stop() })
    resize.observe(canvas)
    started = true
    if (group) {
      const surface = canvas.transferControlToOffscreen()
      group.post({ type: "start", canvas: surface, wasm: threadedWasm, shader, fonts, imports: workerImports,
        frame: frameSize(), display: displayMetrics(), visible: !document.hidden, reduced: reduced.matches,
        dark: dark.matches, blurSupported, primary: host.primary() }, [surface])
    } else {
      module.system_appearance(Number(dark.matches))
      if (module.start(Number(reduced.matches))) throw new Error("Moxy could not open its browser window")
      if (document.hidden) dispatch(VISIBILITY)
      else schedule()
    }
  } catch (error) {
    stop(error)
  }
  return {
    close: () => stop(),
    callWithText(name, id, text) {
      if (closed) return
      if (group) group.post({ type: "call", name, id, text })
      else if (module) withText(text, address => module[name](id, address))
    },
  }
}
