const maxAssetBytes = 32 * 1024 * 1024

async function fetchAsset(url, signal) {
  const response = await fetch(url, { mode: "same-origin", cache: "no-cache", signal })
  if (!response.ok) throw new Error(`Could not load ${url}`)
  const reader = response.body.getReader()
  const chunks = []
  let length = 0
  try {
    while (true) {
      const { done, value } = await reader.read()
      if (done) break
      length += value.byteLength
      if (length > maxAssetBytes) { await reader.cancel(); throw new RangeError("Moxy asset is too large") }
      chunks.push(value)
    }
  } finally { reader.releaseLock() }
  const bytes = new Uint8Array(length)
  let offset = 0
  for (const chunk of chunks) { bytes.set(chunk, offset); offset += chunk.byteLength }
  return bytes
}

export function transfer(module, bytes, receive) {
  if (!bytes?.length) return receive(0, 0)
  const address = module.allocate(bytes.byteLength)
  if (!address) return receive(0, 0)
  try {
    new Uint8Array(module.memory.buffer, address, bytes.byteLength).set(bytes)
    return receive(address, bytes.byteLength)
  } finally { module.release(address) }
}

export class WasiExit extends Error {
  constructor(code) {
    super(`Moxy Wasm exited with status ${code}`)
    this.code = code
  }
}

export async function loadModule(url, host = {}, signal, io = {}) {
  const response = await fetch(url, { signal })
  if (!response.ok) throw new Error(`Could not load ${url}`)
  const compiled = await WebAssembly.compile(await response.arrayBuffer())
  return instantiateModule(compiled, url, host, signal, io)
}

export function instantiateModule(compiled, url, host, signal, io = {}, threads) {
  let memory = threads?.memory
  let module
  const decoder = new TextDecoder()
  const decode = (bytes, options) => decoder.decode(threads ? bytes.slice() : bytes, options)
  const badDescriptor = 8
  const illegalSeek = 70
  const fds = new Set([0, 1, 2])
  const view = () => new DataView(memory.buffer)
  const writeU32 = (offset, value) => view().setUint32(offset, value, true)
  async function requestAsset(id, address) {
    let bytes
    try {
      const data = new Uint8Array(memory.buffer)
      const path = decode(data.subarray(address, data.indexOf(0, address)))
      // Deliver local bytes after the Wasm call that requested them returns.
      bytes = await io.asset?.(path)
      if (bytes === undefined) {
        bytes = await fetchAsset(new URL(path, new URL(url, globalThis.document?.baseURI || location.href)), signal)
      }
    } catch {
      // A failed fetch settles the same request so the view can show its error state.
    }
    if (signal?.aborted) return
    if (transfer(module, bytes, (address, length) => module.asset_ready(id, address, length))) {
      module.work_ready?.()
    }
  }
  const wasi = {
    environ_sizes_get(count, size) {
      writeU32(count, 0)
      writeU32(size, 0)
      return 0
    },
    environ_get() { return 0 },
    fd_prestat_get() { return badDescriptor },
    fd_prestat_dir_name() { return badDescriptor },
    fd_fdstat_get(fd, out) {
      if (!fds.has(fd)) return badDescriptor
      new Uint8Array(memory.buffer, out, 24).fill(0)
      view().setUint8(out, 2)
      view().setBigUint64(out + 8, fd === 0 ? 2n : 64n, true)
      return 0
    },
    fd_fdstat_set_flags(fd, flags) { return fds.has(fd) ? (flags ? 28 : 0) : badDescriptor },
    fd_filestat_get(fd, out) {
      if (!fds.has(fd)) return badDescriptor
      new Uint8Array(memory.buffer, out, 64).fill(0)
      view().setUint8(out + 16, 2)
      view().setBigUint64(out + 24, 1n, true)
      return 0
    },
    fd_close(fd) { return fds.delete(fd) ? 0 : badDescriptor },
    fd_seek(fd) { return fds.has(fd) ? illegalSeek : badDescriptor },
    fd_tell(fd) { return fds.has(fd) ? illegalSeek : badDescriptor },
    path_filestat_get() { return badDescriptor },
    path_open() { return badDescriptor },
    path_unlink_file() { return badDescriptor },
    path_remove_directory() { return badDescriptor },
    clock_time_get(clock, _precision, out) {
      if (clock !== 0 && clock !== 1) return 28
      const ms = clock === 0 ? Date.now() : performance.timeOrigin + performance.now()
      const whole = Math.floor(ms)
      view().setBigUint64(out, BigInt(whole) * 1000000n + BigInt(Math.round((ms - whole) * 1000000)), true)
      return 0
    },
    sched_yield() { return 0 },
    random_get(address, size) {
      const bytes = new Uint8Array(memory.buffer, address, size)
      for (let start = 0; start < size; start += 65536) {
        const chunk = bytes.subarray(start, start + 65536)
        if (threads) chunk.set(crypto.getRandomValues(new Uint8Array(chunk.length)))
        else crypto.getRandomValues(chunk)
      }
      return 0
    },
    fd_read(fd, _vectors, _count, read) {
      if (fd !== 0 || !fds.has(fd)) return badDescriptor
      writeU32(read, 0)
      return 0
    },
    fd_write(fd, vectors, count, written) {
      if (fd === 0 || !fds.has(fd)) return badDescriptor
      let total = 0
      let text = ""
      for (let i = 0; i < count; i++) {
        const address = view().getUint32(vectors + 8 * i, true)
        const size = view().getUint32(vectors + 8 * i + 4, true)
        text += decode(new Uint8Array(memory.buffer, address, size), { stream: true })
        total += size
      }
      text += decoder.decode()
      if (text) (fd === 2 ? (io.stderr || console.error) : (io.stdout || console.log))(text)
      writeU32(written, total)
      return 0
    },
    proc_exit(code) { throw new WasiExit(code) },
  }
  const imports = {
    wasi_snapshot_preview1: io.configureWasi ? io.configureWasi(wasi, () => memory) : wasi,
    moxy_web: { ...host, asset_request: requestAsset },
  }
  if (threads) {
    imports.env = { memory }
    imports.wasi = { "thread-spawn": threads.spawn }
  }
  const instance = new WebAssembly.Instance(compiled, imports)
  module = instance.exports
  memory = module.memory
  if (!threads?.child) module._initialize()
  return module
}

export const batchWords = 4

export function captureScene(module, width, height, scale, time = 0, level = 0.58) {
  const address = module.paint(width, height, scale, time, level)
  if (!address) return null
  const memory = module.memory.buffer
  const view = new DataView(memory, address, 32)
  const table = new Uint32Array(memory, view.getUint32(24, true), view.getUint32(28, true) * 6)
  const textures = new Map()
  for (let i = 0; i < table.length; i += 6) {
    const [address, id, width, height, channels, revision] = table.subarray(i, i + 6)
    textures.set(id, { width, height, channels, revision,
      pixels: new Uint8Array(memory, address, width * height * channels) })
  }
  return {
    source: module,
    items: new Uint8Array(memory, view.getUint32(0, true), view.getUint32(4, true)),
    edges: new Uint8Array(memory, view.getUint32(8, true), view.getUint32(12, true)),
    batches: new Uint32Array(memory, view.getUint32(16, true), view.getUint32(20, true) * batchWords),
    textures,
  }
}

export async function loadFont(module, url, signal) {
  const bytes = await fetchAsset(url, signal)
  if (!transfer(module, bytes, module.register_font)) throw new Error(`Could not register font ${url}`)
}
