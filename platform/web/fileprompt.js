import { importCapacity, importCount, importLimit, importsRoot } from "./files.js"
import { transfer } from "./wasm.js"

const encoder = new TextEncoder()

async function readFiles(files) {
  const length = files.reduce((sum, file) => sum + file.size, 0)
  if (length > importCapacity || files.length > importCount || files.some(file => file.size > importLimit)) {
    throw new Error("The selected files exceed the browser import limit.")
  }
  const entries = []
  for (const file of files) entries.push([file.name, await file.arrayBuffer()])
  return entries
}

export function pathPicker(parent, receive) {
  let pending

  function cancel(request) {
    if (pending?.request !== request) return
    pending.input.remove()
    pending = null
  }

  return {
    open(request, multiple) {
      const input = document.createElement("input")
      input.type = "file"
      input.multiple = !!multiple
      input.hidden = true
      const selection = { request, input }
      pending = selection
      parent.append(input)
      function finish(files, error) {
        if (pending !== selection) return
        cancel(request)
        receive({ request, files, error })
      }
      input.addEventListener("change", async () => {
        let files
        try { files = await readFiles([...input.files]) }
        catch (error) { finish(null, error.message); return }
        finish(files)
      }, { once: true })
      input.addEventListener("cancel", () => finish([]), { once: true })
      try { input.showPicker() }
      catch (error) {
        const message = error.name === "NotAllowedError" ? "Open the file picker from a user action." : error.message
        queueMicrotask(() => finish(null, message))
      }
    },
    cancel,
    close() { if (pending) cancel(pending.request) },
  }
}

export function deliverPaths(module, directory, { request, files, error }) {
  if (!module.path_pending(request)) return
  const item = 1, selected = 2, cancelled = 3, failed = 4
  const receive = (status, value) => {
    const bytes = value ? encoder.encode(value + "\0") : null
    transfer(module, bytes, address => module.path_result(request, status, address))
  }
  if (error) { receive(failed, error.replaceAll("\0", "\ufffd")); return }
  if (!files?.length) { receive(cancelled); return }
  const entries = files.map(([name, bytes], index) => [
    `${request}-${index}-${name.replace(/[\/\0]/g, "_")}`, bytes,
  ])
  const paths = entries.map(([name]) => encoder.encode(`${importsRoot}/${name}\0`))
  const length = paths.reduce((sum, path) => sum + path.length, 0)
  const address = module.allocate(length)
  if (!address) { receive(failed, "Could not allocate the selected paths."); return }
  try {
    if (!directory.install(entries)) { receive(failed, "The browser import directory is full."); return }
    let offset = address
    for (const path of paths) {
      new Uint8Array(module.memory.buffer, offset, path.length).set(path)
      module.path_result(request, item, offset)
      offset += path.length
    }
  } finally { module.release(address) }
  receive(selected)
}
