import { createRenderer } from "./renderer.js"
import { batchWords, loadModule, loadFont, captureScene } from "./wasm.js"

const status = document.querySelector("#status")
const canvas = document.querySelector("#scene")
const assetHeight = 688

function pixelExpect(pixels, width, scale = 1) {
  return (x, y, r, g, b) => {
    const at = (y * scale * width + x * scale) * 4
    const actual = pixels.slice(at, at + 4)
    const wanted = [r, g, b, 255]
    if (actual.some((value, i) => Math.abs(value - wanted[i]) > (i < 3 ? 3 : 0))) {
      throw new Error(`Pixel (${x}, ${y}) at ${scale}× was ${actual}, expected ${wanted}`)
    }
  }
}

function checkPixels(pixels, width) {
  const expect = pixelExpect(pixels, width)
  expect(39, 20, 131, 0, 124)
  expect(119, 20, 143, 83, 160)
  expect(200, 10, 255, 255, 255)
  expect(200, 30, 0, 0, 0)
  expect(55, 45, 34, 51, 68)
  expect(45, 45, 255, 255, 255)
  expect(91, 51, 34, 51, 68)
  expect(82, 43, 255, 255, 255)
  expect(183, 60, 255, 255, 255)
  expect(190, 60, 37, 79, 166)
  expect(197, 60, 255, 255, 255)
  expect(197, 47, 37, 79, 166)
  expect(197, 42, 255, 255, 255)
  expect(211, 60, 37, 79, 166)
  expect(215, 60, 255, 255, 255)
  expect(11, 102, 255, 0, 0)
  expect(223, 150, 255, 255, 255)
  for (let x = 11; x < 223; x++) {
    const at = (102 * width + x) * 4
    expect(x, 150, pixels[at], pixels[at + 1], pixels[at + 2])
  }
  expect(8, 184, 255, 255, 255)
  expect(67, 184, 182, 80, 76)
  expect(35, 226, 46, 99, 133)
  expect(77, 186, 48, 38, 90)
  expect(85, 186, 225, 236, 240)
  expect(227, 186, 48, 38, 90)
  expect(230, 189, 225, 236, 240)
  expect(110, 265, 159, 95, 191)
  const square = pixels[(296 * width + 9) * 4]
  const rounded = pixels[(296 * width + 58) * 4]
  if (rounded <= square + 120) throw new Error("Rounded shadow did not follow the corner radius")
}

function checkDecorations(pixels, width, scale) {
  const expect = pixelExpect(pixels, width, scale)
  expect(182, 256, 255, 255, 255)
  expect(185, 257, 204, 51, 68)
  expect(185, 251, 255, 255, 255)
  expect(198, 252, 204, 51, 68)
  expect(198, 257, 255, 255, 255)
  expect(185, 279, 128, 128, 255)
  expect(190, 293, 0, 0, 0)
  expect(20, 233, 255, 255, 255)
  expect(20, 234, 37, 79, 166)
  expect(20, 235, 255, 255, 255)
  expect(17, 234, 255, 255, 255)
  expect(110, 236, 18, 145, 83)
  expect(110, 237, 255, 255, 255)
  if (scale === 2) {
    expect(20, 233.5, 37, 79, 166)
    expect(20, 234.5, 255, 255, 255)
    expect(110, 236.5, 255, 255, 255)
  }
}

function checkDecorationRuns(pixels, width, scale) {
  const kind = (x, y) => {
    const at = (y * width + x) * 4
    const [r, g, b] = pixels.subarray(at, at + 3)
    if (r > g + 50 && r > b + 45) return 1
    if (g > r + 65 && g > b + 35) return 2
    return 0
  }
  let waves = 0, strikes = 0
  for (let y = 368 * scale; y < 400 * scale; y++) {
    for (let x = 8 * scale; x < 66 * scale; x++) {
      const decoration = kind(x, y)
      if (decoration !== kind(x + 100 * scale, y)) {
        throw new Error(`Decoration differs at (${x}, ${y}) at ${scale}×`)
      }
      if (decoration === 1) waves++
      if (decoration === 2) strikes++
    }
  }
  if (waves <= 25 * scale ** 2 || strikes <= 60 * scale ** 2) {
    throw new Error(`Expected an underline and a strikethrough at ${scale}×, got ${waves} and ${strikes} pixels`)
  }
}

function checkUnderlineGaps(pixels, width, scale) {
  let ink = 0
  for (let dy = 0; dy < 6 * scale; dy++) {
    for (let x = 8 * scale; x < 132 * scale; x++) {
      const at = ((10 * scale + dy) * width + x) * 4
      const drawn = ((23 * scale + dy) * width + x) * 4
      const point = (x + 0.5) / scale
      const gap = point < 16 || point >= 120 || (point >= 28 && point < 57)
        || (point >= 78 && point < 84)
      for (let channel = 0; channel < 4; channel++) {
        const expected = gap ? 255 : pixels[at + channel]
        if (Math.abs(pixels[drawn + channel] - expected) > 1) {
          throw new Error(`Underline phase or clip changed at (${x}, ${dy}) at ${scale}×`)
        }
      }
      if (!gap && pixels[at + 1] < 235) ink++
    }
  }
  if (ink <= 40 * scale ** 2) throw new Error(`No visible wave at ${scale}×`)
  const expect = pixelExpect(pixels, width, scale)
  const y = Math.floor(36.5 * scale) / scale
  expect(15, y, 255, 255, 255)
  expect(26, y, 37, 79, 166)
  expect(45, y, 255, 255, 255)
  expect(72, y, 37, 79, 166)
  expect(40, 42, 255, 255, 255)
}

function checkTextRendering(pixels, width, lcd) {
  let ink = 0, fringes = 0
  for (let y = 8; y < 62; y++) {
    for (let x = 8; x < 68; x++) {
      const gray = (y * width + x) * 4
      const [r, g, b] = pixels.subarray(gray, gray + 3)
      if (r !== g || g !== b) throw new Error("Grayscale text produced color fringes")
      if (r < 200) ink++
      if (x + 80 >= 109 && x + 80 < 114 && y >= 27 && y < 32) continue
      const rgb = gray + 80 * 4
      const [red, green, blue] = pixels.subarray(rgb, rgb + 3)
      if (Math.max(red, green, blue) - Math.min(red, green, blue) > 2) fringes++
    }
  }
  if (ink < 40 || (lcd ? fringes < 10 : fringes !== 0)) {
    throw new Error(`Expected ${lcd ? "LCD" : "grayscale"} text, got ${fringes} fringe pixels`)
  }
  pixelExpect(pixels, width)(111, 29, 36, 89, 129)
}

function checkShadows(pixels, width) {
  const expect = pixelExpect(pixels, width)
  expect(24, 332, 226, 235, 238)
  expect(63, 323, 199, 69, 60)
  expect(63, 333, 37, 79, 166)
  expect(80, 345, 255, 255, 255)
  expect(90, 337, 255, 255, 255)
  expect(95, 318, 255, 255, 255)
  expect(96, 337, 18, 145, 83)
  expect(101, 337, 199, 69, 60)
  expect(120, 337, 226, 235, 238)
  expect(120, 372, 37, 79, 166)
  expect(38, 372, 255, 255, 255)
  const channel = (x, y) => pixels[(y * width + x) * 4]
  const near = channel(200, 349), tail = channel(200, 356)
  if (!(near < 220 && tail > near + 25 && tail < 255)) {
    throw new Error(`Drop shadow did not fade beyond its bounds: ${near}, ${tail}`)
  }
  expect(200, 362, 255, 255, 255)
  if (!(channel(163, 375) < 170 && channel(186, 375) > 245)) {
    throw new Error("Inset shadow did not fade toward the center")
  }
}

function checkGlyphs(pixels, width, scale) {
  const count = (left, right, color) => {
    let total = 0
    for (let y = 324 * scale; y < 364 * scale; y++) {
      for (let x = left * scale; x < right * scale; x++) {
        const index = (y * width + x) * 4
        const [r, g, b] = pixels.subarray(index, index + 3)
        if (color(r, g, b)) total++
      }
    }
    return total
  }
  const red = (r, g, b) => r > g + 40 && r > b + 40
  const green = (r, g, b) => g > r + 30 && g > b + 10
  const blue = (r, g, b) => r === 36 && g === 89 && b === 129
  if (count(12, 31, red) < 10 * scale ** 2 || count(31, 61, red) !== 0) {
    throw new Error("The regular glyph draw did not respect the Moxy clip")
  }
  if (count(64, 86, green) < 10 * scale ** 2 || count(86, 108, blue) !== 22 * 40 * scale ** 2) {
    throw new Error("The rich glyph draw did not preserve painter order")
  }
}

function checkAssetPixels(pixels, width, surface) {
  for (const [x, y, expected] of [[8, 512, "255,255,255"], [24, 512, "187,157,247"],
    [92, 516, "224,32,48"], [132, 516, "16,192,96"], [175, 513, "44,110,100"],
    [208, 512, surface]]) {
    const offset = (y * width + x) * 4
    if (pixels.subarray(offset, offset + 3).join(",") !== expected) {
      throw new Error(`Asset pixel (${x}, ${y}) was ${pixels.subarray(offset, offset + 3)}, expected ${expected}`)
    }
  }
  const expect = pixelExpect(pixels, width)
  expect(36, 580, 187, 157, 247)
  expect(77, 553, 255, 255, 255)
  expect(130, 553, 170, 170, 170)
  expect(77, 606, 170, 170, 170)
  expect(130, 606, 255, 255, 255)
  expect(105, 576, 170, 170, 170)
  expect(165, 573, 255, 255, 255)
  expect(172, 573, 255, 255, 255)
  expect(193, 573, 213, 213, 213)
  expect(90, 637, 74, 74, 74)
  expect(122, 637, 148, 148, 148)
  expect(165, 617, 74, 74, 74)
  expect(210, 617, 255, 255, 255)
  expect(188, 640, 74, 74, 74)
}

async function loadAssetScene(module, width, level) {
  for (let attempt = 0; attempt < 200; attempt++) {
    const scene = captureScene(module, width, assetHeight, 1, 0, level)
    const visible = drawnTextures(scene)
    const filesLoaded = visible.some(([, texture]) => texture.width === 144 && texture.height === 80)
      && visible.some(([, texture]) => texture.width === 2 && texture.pixels[0] === 60)
    if (filesLoaded) return scene
    await new Promise(resolve => setTimeout(resolve, 10))
  }
  throw new Error("Browser assets did not load")
}

function drawnTextures(scene) {
  const ids = new Set(scene.batches.filter((_, i) => i % batchWords === 2))
  return [...scene.textures].filter(([id]) => ids.has(id))
}

async function checkStaleAssetResponse(width) {
  const pending = []
  const module = await loadModule("./paint.wasm", {}, undefined, {
    asset(path) {
      if (path !== "tests/assets/pixel.png") return undefined
      return new Promise(resolve => pending.push(resolve))
    },
  })
  const bitmap = new Uint8Array(await (await fetch("./tests/assets/pixel.png")).arrayBuffer())
  try {
    await loadFont(module, "./font.ttf")
    captureScene(module, width, assetHeight, 1, 0, 0.58)
    captureScene(module, width, assetHeight, 1, 0, 0.25)
    if (pending.length !== 2) throw new Error("The reload did not replace a pending image request")
    pending[0](bitmap)
    await new Promise(resolve => setTimeout(resolve, 0))
    const waiting = captureScene(module, width, assetHeight, 1, 0, 0.25)
    if (drawnTextures(waiting).some(([, texture]) => texture.width === 2 && texture.pixels[0] === 60)) {
      throw new Error("A stale response filled the replacement image request")
    }
    pending[1](bitmap)
    await loadAssetScene(module, width, 0.25)
    if (pending.length !== 2) throw new Error("The replacement request fetched the image twice")
  } finally {
    for (const resolve of pending) resolve(null)
    module.destroy()
  }
}

try {
  const [module, shader] = await Promise.all([
    loadModule("./paint.wasm"),
    fetch("./scene.wgsl").then(response => {
      if (!response.ok) throw new Error("Could not load the Moxy shader")
      return response.text()
    }),
  ])
  const renderer = await createRenderer(canvas, shader)
  const width = canvas.width, height = canvas.height
  for (const layerHeight of [72, 74]) {
    canvas.height = layerHeight
    const layered = layerHeight === 72
    const probe = captureScene(module, width, layerHeight, 1)
    const batches = probe.batches.length / batchWords
    const wanted = layered ? 2 : 3
    if (batches !== wanted) throw new Error(`Expected ${wanted} paint batches, got ${batches}`)
    const check = pixelExpect(await renderer.readPixels(probe, width, layerHeight), width)
    check(16, 14, 236, 155, 84)
    check(37, 14, 52, 143, 148)
    check(58, 14, 236, 155, 84)
    check(103, 22, 190, 85, 90)
    check(115, 22, ...(layered ? [66, 92, 168] : [190, 85, 90]))
    check(145, 24, 236, 199, 109)
  }
  canvas.height = 76
  const revisions = captureScene(module, width, 76, 1)
  const revisionPixel = pixelExpect(await renderer.readPixels(revisions, width, 76), width)
  revisionPixel(16, 14, 236, 155, 84)
  revisionPixel(37, 14, 52, 143, 148)
  canvas.width = width
  canvas.height = height
  const scene = captureScene(module, width, height, 1)
  const pixels = await renderer.readPixels(scene, width, height)
  checkPixels(pixels, width)
  checkDecorations(pixels, width, 1)
  checkShadows(pixels, width)
  const expect = pixelExpect(pixels, width)
  expect(19, 426, 255, 255, 255)
  expect(24, 426, 37, 79, 166)
  expect(42, 425, 255, 255, 255)
  expect(43, 410, 37, 79, 166)
  expect(43, 405, 255, 255, 255)
  expect(125, 433, 18, 145, 83)
  expect(125, 417, 255, 255, 255)
  expect(202, 410, 199, 69, 60)
  expect(213, 410, 255, 255, 255)
  expect(209, 424, 199, 69, 60)
  expect(216, 424, 255, 255, 255)
  expect(12, 473, 255, 255, 255)
  expect(17, 473, 37, 79, 166)
  expect(102, 473, 37, 79, 166)
  expect(100, 468, 255, 255, 255)
  expect(160, 469, 37, 79, 166)
  expect(17, 506, 255, 255, 255)
  expect(21, 506, 18, 145, 83)
  expect(25, 506, 255, 255, 255)
  expect(31, 506, 18, 145, 83)
  expect(35, 506, 255, 255, 255)
  expect(45, 506, 18, 145, 83)
  expect(185, 498, 199, 69, 60)
  expect(185, 504, 255, 255, 255)
  expect(221, 497, 37, 79, 166)
  expect(217, 501, 37, 79, 166)
  expect(220, 504, 37, 79, 166)
  expect(216, 496, 255, 255, 255)
  await loadFont(module, "./font.ttf")
  for (const scale of [1, 2]) {
    canvas.width = width * scale
    canvas.height = 400 * scale
    const fontScene = captureScene(module, width, 400, scale)
    const [[id, mask]] = fontScene.textures
    if (fontScene.textures.size !== 1 || mask.channels !== 1) {
      throw new Error("Expected a single glyph mask atlas")
    }
    const scaledPixels = await renderer.readPixels(fontScene, width, 400)
    checkGlyphs(scaledPixels, canvas.width, scale)
    checkDecorationRuns(scaledPixels, canvas.width, scale)
    if (scale === 2) checkDecorations(scaledPixels, canvas.width, scale)
    const next = captureScene(module, width, 400, scale)
    if (next.textures.get(id)?.revision !== mask.revision) {
      throw new Error("Glyphs were rasterized again for an identical frame")
    }
  }
  module.destroy()
  canvas.width = width
  canvas.height = 480
  const atlasScene = captureScene(module, width, 480, 1)
  const textures = atlasScene.batches.filter((_, index) => index % batchWords === 2)
  if (atlasScene.textures.size !== 2 || textures.length !== 3 || textures[0] !== textures[2]
    || textures[0] === textures[1]) {
    throw new Error(`Expected draws from two atlas pages in painter order, got ${textures}`)
  }
  const atlasPixels = await renderer.readPixels(atlasScene, width, 480)
  for (const [x, expected] of [[168, "168,46,27"], [192, "7,102,75"],
    [212, "36,89,129"], [224, "168,46,27"], [234, "36,89,129"]]) {
    const offset = (440 * width + x) * 4
    if (atlasPixels.subarray(offset, offset + 3).join(",") !== expected) {
      throw new Error(`Incorrect glyph color after switching atlas pages at x=${x}`)
    }
  }
  canvas.height = assetHeight
  const loaded = await loadAssetScene(module, width, 0.58)
  const photos = drawnTextures(loaded).filter(([, texture]) => texture.width === 2 && texture.pixels[0] === 60)
  if (photos.length !== 1) throw new Error("Image styles should share one cached texture")
  const [[photo]] = photos
  const [stream, first] = [...loaded.textures].find(([, texture]) => texture.width === 2 && texture.pixels[0] === 128)
  checkAssetPixels(await renderer.readPixels(loaded, width, assetHeight), width, "255,127,127")
  const updated = captureScene(module, width, assetHeight, 1, 0, 0.8)
  if (updated.textures.get(stream)?.revision !== first.revision + 1 || !updated.textures.has(photo)) {
    throw new Error("The texture cache did not preserve the live surface and still image identities")
  }
  checkAssetPixels(await renderer.readPixels(updated, width, assetHeight), width, "127,255,255")
  captureScene(module, width, assetHeight, 1, 0, 0.25)
  const reloaded = await loadAssetScene(module, width, 0.25)
  const [replacement] = drawnTextures(reloaded).find(([, texture]) => texture.width === 2 && texture.pixels[0] === 60)
  if (replacement === photo) throw new Error("The reloaded image did not replace its cached texture")
  checkAssetPixels(await renderer.readPixels(reloaded, width, assetHeight), width, "255,127,127")
  await checkStaleAssetResponse(width)
  for (const scale of [1, 2, 4]) {
    canvas.width = width * scale
    canvas.height = 78 * scale
    const fitted = captureScene(module, width, 78, scale)
    const check = pixelExpect(await renderer.readPixels(fitted, width, 78), canvas.width, scale)
    for (const y of [8, 36]) {
      check(14, y + 10, 255, 255, 255)
      check(24, y + 10, 224, 32, 48)
      check(35, y + 10, 16, 192, 96)
      check(24, y + 4, 255, 255, 255)
      check(66, y + 5, 224, 32, 48)
      check(74, y + 5, 16, 192, 96)
      check(66, y + 1, 255, 255, 255)
      check(116, y + 3, 224, 32, 48)
      check(126, y + 3, 16, 192, 96)
      check(135, y + 3, 255, 255, 255)
      check(164, y + 3, 224, 32, 48)
      check(168, y + 3, 255, 255, 255)
      check(164, y + 7, 255, 255, 255)
    }
  }
  for (const scale of [1, 2, 4]) {
    canvas.width = width * scale
    canvas.height = 82 * scale
    const scene = captureScene(module, width, 82, scale)
    checkUnderlineGaps(await renderer.readPixels(scene, width, 82), canvas.width, scale)
  }
  canvas.width = width
  canvas.height = 84
  module.subpixel_available(Number(renderer.supportsSubpixel))
  renderer.setOpaque(true)
  const textScene = captureScene(module, width, 84, 1)
  const hasLcdBatch = textScene.batches.some((value, index) => index % batchWords === 3 && value === 1)
  if (hasLcdBatch !== renderer.supportsSubpixel) throw new Error("Unexpected LCD batch selection")
  checkTextRendering(await renderer.readPixels(textScene, width, 84), width, renderer.supportsSubpixel)
  renderer.setOpaque(false)
  checkTextRendering(await renderer.readPixels(textScene, width, 84), width, false)
  canvas.width = width
  canvas.height = height
  renderer.render(captureScene(module, width, height, 1), width, height)
  module.destroy()
  document.documentElement.dataset.result = "passed"
  status.textContent = `WebGPU paint, paths, shadows, glyphs, images, SVGs, surfaces, and ${renderer.supportsSubpixel ? "LCD text with grayscale fallback" : "grayscale text"} passed.`
} catch (error) {
  document.documentElement.dataset.result = "failed"
  status.textContent = String(error)
  console.error(error)
}
