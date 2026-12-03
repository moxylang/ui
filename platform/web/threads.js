import { instantiateModule } from "./wasm.js"

export function supportsThreads() {
  return globalThis.crossOriginIsolated && typeof SharedArrayBuffer === "function"
}

export function workerGroup(url, receive, fail, threaded = true) {
  const root = new Worker(url, { type: "module" })
  const workers = new Set()
  function attach(worker) {
    workers.add(worker)
    worker.onmessage = ({ data }) => {
      if (!workers.has(worker)) return
      if (data?.type === "spawn" && threaded) {
        try {
          const child = new Worker(new URL("./thread.js", import.meta.url).href, { type: "module" })
          attach(child)
          child.postMessage(data)
        } catch { fail(new Error("Could not start a Moxy worker thread.")) }
      } else if (data?.type === "wake" && worker !== root) {
        root.postMessage(data)
      } else if (data?.type === "exited" && worker !== root) {
        workers.delete(worker)
        worker.terminate()
      } else if (data?.type === "error") {
        fail(new Error(data.message))
      } else if (worker === root) {
        receive(data)
      }
    }
    worker.onerror = event => { if (workers.has(worker)) fail(new Error(event.message || "The Moxy worker stopped.")) }
    worker.onmessageerror = () => { if (workers.has(worker)) fail(new Error("Could not read a Moxy worker message.")) }
  }
  attach(root)
  return {
    post(data, transfer = []) { if (workers.has(root)) root.postMessage(data, transfer) },
    close() {
      for (const worker of workers) worker.terminate()
      workers.clear()
    },
  }
}

export async function loadThreadedModule(url, host, io, signal) {
  if (typeof DedicatedWorkerGlobalScope === "undefined" || !(self instanceof DedicatedWorkerGlobalScope)) {
    throw new Error("Run the threaded Moxy module in a dedicated worker")
  }
  if (!supportsThreads()) throw new Error("Moxy threads need a cross-origin isolated page")
  const response = await fetch(url, { signal })
  if (!response.ok) throw new Error(`Could not load ${url}`)
  const compiled = await WebAssembly.compile(await response.arrayBuffer())
  // Keep these page counts in sync with the threaded linker's memory limits.
  const memory = new WebAssembly.Memory({ initial: 32, maximum: 4096, shared: true })
  const counter = new SharedArrayBuffer(4)
  return instantiateModule(compiled, url, host, signal, io, threadHost({ compiled, memory, counter }))
}

export function threadHost({ compiled, memory, counter }, child = false) {
  const sequence = new Int32Array(counter)
  return {
    memory, child,
    spawn(start) {
      const id = Atomics.add(sequence, 0, 1) + 1
      if (id >= 0x20000000) return -6
      try {
        // The browser window owns every worker in the group, including nested threads.
        self.postMessage({ type: "spawn", compiled, memory, counter, id, start })
      } catch {
        return -6
      }
      return id
    },
  }
}
