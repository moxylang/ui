import { transfer } from "./wasm.js"

const png = 1, empty = 2, unavailable = 3, denied = 4
const type = "image/png"
const maximum = 64 * 1024 * 1024

export function clipboardBytes(module, address, length) {
  return address ? new Uint8Array(module.memory.buffer, address, length).slice().buffer : null
}

export async function requestClipboardImage(request, bytes) {
  const clipboard = navigator.clipboard
  if (bytes ? !clipboard?.write || !globalThis.ClipboardItem : !clipboard?.read)
    return { request, status: unavailable }
  try {
    if (bytes) {
      await clipboard.write([new ClipboardItem({ [type]: new Blob([bytes], { type }) })])
      return { request, status: png }
    }
    const entries = await clipboard.read()
    const entry = entries.find(item => item.types.includes(type))
    if (!entry) return { request, status: empty }
    const image = await entry.getType(type)
    if (image.size === 0 || image.size > maximum) return { request, status: empty }
    return { request, status: png, bytes: await image.arrayBuffer() }
  } catch (error) {
    return { request, status: error?.name === "NotAllowedError" ||
      error?.name === "SecurityError" ? denied : unavailable }
  }
}

export function deliverClipboardImage(module, { request, status, bytes }) {
  if (!module.clipboard_image_pending(request)) return
  const data = bytes ? new Uint8Array(bytes) : null
  transfer(module, data, (address, length) =>
    module.clipboard_image_result(request, data && !address ? unavailable : status, address, length))
}
