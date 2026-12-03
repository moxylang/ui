import { instantiateModule } from "./wasm.js"
import { threadHost } from "./threads.js"

self.onmessage = ({ data }) => {
  const { compiled, id, start } = data
  const threads = threadHost(data, true)
  const imports = {}
  for (const spec of WebAssembly.Module.imports(compiled)) {
    if (spec.module === "moxy_web") {
      imports[spec.name] = () => { throw new Error(`Moxy thread called ${spec.name} on the host`) }
    }
  }
  imports.wake = () => self.postMessage({ type: "wake" })
  try {
    const module = instantiateModule(compiled, location.href, imports, undefined, {}, threads)
    module.wasi_thread_start(id, start)
    self.postMessage({ type: "exited" })
  } catch (error) {
    self.postMessage({ type: "error", message: error.message })
  } finally {
    self.close()
  }
}
