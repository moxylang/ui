import { batchWords } from "./wasm.js"

const instanceBytes = 128
const edgeBytes = 16

export async function createRenderer(canvas, shaderSource) {
  const adapter = await navigator.gpu?.requestAdapter()
  if (!adapter) throw new Error("WebGPU is unavailable")
  const requiredFeatures = adapter.features.has("dual-source-blending") ? ["dual-source-blending"] : []
  const device = await adapter.requestDevice({ requiredFeatures }).catch(error => {
    if (!requiredFeatures.length) throw error
    return adapter.requestDevice()
  })
  const context = canvas.getContext("webgpu")
  if (!context) throw new Error("Could not create the Moxy WebGPU canvas")
  const format = navigator.gpu.getPreferredCanvasFormat()
  let clearAlpha = 0
  context.configure({
    device, format, alphaMode: "premultiplied",
    usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC,
  })
  const sceneLayout = device.createBindGroupLayout({
    entries: [
      { binding: 0, visibility: GPUShaderStage.VERTEX | GPUShaderStage.FRAGMENT,
        buffer: { type: "read-only-storage" } },
      { binding: 1, visibility: GPUShaderStage.FRAGMENT, buffer: { type: "read-only-storage" } },
      { binding: 2, visibility: GPUShaderStage.VERTEX, buffer: { type: "uniform" } },
    ],
  })
  const textureLayout = device.createBindGroupLayout({
    entries: [
      { binding: 0, visibility: GPUShaderStage.FRAGMENT, texture: { sampleType: "float" } },
      { binding: 1, visibility: GPUShaderStage.FRAGMENT, sampler: { type: "filtering" } },
    ],
  })
  const layout = device.createPipelineLayout({ bindGroupLayouts: [sceneLayout, textureLayout] })
  function makePipeline(code, lcd) {
    const shader = device.createShaderModule({ code })
    return device.createRenderPipelineAsync({
      label: lcd ? "Moxy LCD text" : "Moxy scene", layout,
      vertex: { module: shader, entryPoint: "vertex" },
      fragment: {
        module: shader, entryPoint: lcd ? "lcd_fragment" : "fragment",
        targets: [{
          format,
          blend: {
            color: { srcFactor: "one", dstFactor: lcd ? "one-minus-src1" : "one-minus-src-alpha" },
            alpha: { srcFactor: "one", dstFactor: "one-minus-src-alpha" },
          },
        }],
      },
      primitive: { topology: "triangle-list" },
    })
  }
  const pipeline = await makePipeline(shaderSource, false)
  let lcdPipeline
  if (device.features.has("dual-source-blending")) {
    try {
      const response = await fetch(new URL("./lcd.wgsl", import.meta.url))
      if (response.ok) {
        const lcd = await response.text()
        lcdPipeline = await makePipeline(`enable dual_source_blending;\n${shaderSource}\n${lcd}`, true)
      }
    } catch (error) {
      console.warn("WebGPU LCD text is unavailable", error)
    }
  }
  const globals = device.createBuffer({
    label: "Moxy frame size", size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST,
  })
  const blank = device.createTexture({
    label: "Moxy blank atlas", size: [1, 1], format: "rgba8unorm",
    usage: GPUTextureUsage.TEXTURE_BINDING,
  })
  const sampler = device.createSampler({ magFilter: "linear", minFilter: "linear" })
  function bindTexture(texture) {
    return device.createBindGroup({
      layout: textureLayout,
      entries: [{ binding: 0, resource: texture.createView() }, { binding: 1, resource: sampler }],
    })
  }
  const emptyAtlas = bindTexture(blank)
  const textures = new Map()
  let textureSource
  const maxStorage = device.limits.maxStorageBufferBindingSize
  let instances, edges, sceneBindings

  function storage(current, required, label) {
    if (current && current.size >= required) return current
    if (required > maxStorage) throw new RangeError(`${label} exceeds the device storage limit`)
    const size = Math.min(maxStorage, 2 ** Math.ceil(Math.log2(Math.max(4096, required))))
    current?.destroy()
    return device.createBuffer({ label, size, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST })
  }

  function upload(scene, width, height) {
    const nextInstances = storage(instances, scene.items.byteLength, "Moxy instances")
    const nextEdges = storage(edges, scene.edges.byteLength, "Moxy edges")
    if (nextInstances !== instances || nextEdges !== edges) {
      instances = nextInstances
      edges = nextEdges
      sceneBindings = device.createBindGroup({
        layout: sceneLayout,
        entries: [
          { binding: 0, resource: { buffer: instances } },
          { binding: 1, resource: { buffer: edges } },
          { binding: 2, resource: { buffer: globals } },
        ],
      })
    }
    if (scene.items.byteLength) device.queue.writeBuffer(instances, 0, scene.items)
    if (scene.edges.byteLength) device.queue.writeBuffer(edges, 0, scene.edges)
    device.queue.writeBuffer(globals, 0, new Float32Array([width, height, 0, 0]))
  }

  function uploadTextures(scene) {
    if (textureSource !== scene.source) {
      for (const entry of textures.values()) entry.texture.destroy()
      textures.clear()
      textureSource = scene.source
    }
    for (const [id, entry] of textures) {
      if (scene.textures.has(id)) continue
      entry.texture.destroy()
      textures.delete(id)
    }
    for (const [id, pixels] of scene.textures) {
      let entry = textures.get(id)
      const { width, height, channels, revision } = pixels
      if (entry?.revision === revision) continue
      if (entry?.width !== width || entry?.height !== height || entry?.channels !== channels) {
        entry?.texture.destroy()
        const texture = device.createTexture({
          label: "Moxy scene texture", size: [width, height],
          format: channels === 1 ? "r8unorm" : "rgba8unorm",
          usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST,
        })
        entry = { texture, binding: bindTexture(texture), width, height, channels }
        textures.set(id, entry)
      }
      device.queue.writeTexture({ texture: entry.texture }, pixels.pixels,
        { bytesPerRow: width * channels }, [width, height])
      entry.revision = revision
    }
  }

  function draw(scene, width, height, capture) {
    if (scene.items.byteLength % instanceBytes || scene.edges.byteLength % edgeBytes) {
      throw new Error("Invalid Moxy scene data")
    }
    upload(scene, width, height)
    uploadTextures(scene)
    const target = context.getCurrentTexture()
    const encoder = device.createCommandEncoder()
    const pass = encoder.beginRenderPass({
      colorAttachments: [{
        view: target.createView(), loadOp: "clear", storeOp: "store", clearValue: [0, 0, 0, clearAlpha],
      }],
    })
    pass.setPipeline(pipeline)
    pass.setBindGroup(0, sceneBindings)
    let current = pipeline
    for (let i = 0; i < scene.batches.length; i += batchWords) {
      const [start, count, texture, lcd] = scene.batches.subarray(i, i + batchWords)
      const next = lcd && clearAlpha === 1 && lcdPipeline ? lcdPipeline : pipeline
      if (current !== next) {
        pass.setPipeline(next)
        current = next
      }
      pass.setBindGroup(1, texture ? textures.get(texture).binding : emptyAtlas)
      pass.draw(6, count, 0, start)
    }
    pass.end()
    if (capture) {
      encoder.copyTextureToBuffer({ texture: target }, capture, [canvas.width, canvas.height])
    }
    device.queue.submit([encoder.finish()])
  }

  return {
    lost: device.lost,
    supportsSubpixel: Boolean(lcdPipeline),
    setOpaque(opaque) { clearAlpha = opaque ? 1 : 0 },
    render(scene, width, height) {
      draw(scene, width, height)
    },
    async readPixels(scene, width, height) {
      const rowBytes = canvas.width * 4
      const bytesPerRow = Math.ceil(rowBytes / 256) * 256
      const buffer = device.createBuffer({
        label: "Moxy pixel readback", size: bytesPerRow * canvas.height,
        usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ,
      })
      try {
        draw(scene, width, height, { buffer, bytesPerRow })
        await buffer.mapAsync(GPUMapMode.READ)
        const raw = new Uint8Array(buffer.getMappedRange())
        const data = new Uint8ClampedArray(rowBytes * canvas.height)
        for (let y = 0; y < canvas.height; y++) {
          data.set(raw.subarray(y * bytesPerRow, y * bytesPerRow + rowBytes), y * rowBytes)
        }
        if (format === "bgra8unorm") {
          for (let i = 0; i < data.length; i += 4) [data[i], data[i + 2]] = [data[i + 2], data[i]]
        }
        return data
      } finally {
        buffer.destroy()
      }
    },
    destroy() {
      context.unconfigure()
      device.destroy()
    },
  }
}
