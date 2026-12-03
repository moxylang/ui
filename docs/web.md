# WebGPU renderer

The experimental browser renderer compiles the Moxy scene, path tiler, and
glyph atlas to WebAssembly and shares the desktop wgpu instance format and
WGSL shader. It uses the Linux text shaper. The browser host fetches font
files and registers their bytes with
the Wasm module before drawing text. The browser test reads pixels back from
the GPU to check the shared desktop paint scene, glyph clipping, and painter
order across atlas pages. It also checks that identical frames reuse the atlas.

The browser host supports one canvas window opened through `run` and
`open_window`, with shared flex, grid, and block layout and Moxy focus, pointer,
scroll, and keyboard routing. It uses browser frame callbacks and timers, a
positioned text input proxy for composition and clipboard events, and an ARIA
mirror for control semantics. Kitchen Sink exercises these APIs through its
shared Controls, Renderer, Layout, and Language views. Its executable language
examples run in isolated Web Workers.

The optional threaded build moves the Moxy window runtime and WebGPU renderer
to a dedicated worker using `OffscreenCanvas`. The browser page forwards input
and exposes accessibility semantics. `spawn_background_for` runs work in the
same thread pool implementation used on desktop and delivers results to the Moxy
window worker. The threaded build also runs Moxy Futures in the Language examples.

Image paths are fetched from the same origin, relative to the Wasm module.
Moxy tracks pending requests and caches decoded files and inline SVGs. Reloading
invalidates the previous request so a late response cannot replace the current image.
The browser backend composites JPEG, PNG, GIF, WebP, file and inline SVGs,
and premultiplied RGBA `SurfaceStream` frames through the shared GPU shader.
GIF, APNG, and animated WebP use the desktop frame scheduler. The browser
pixel test also exercises asset reload and updates to a live texture.
Install Zig and the `wasm32-wasip1` Rust target, then serve the build from the
workspace root and open `http://127.0.0.1:8080` in a WebGPU browser.

```sh
rustup target add wasm32-wasip1
make -C ui webtest
python3 -m http.server --bind 127.0.0.1 --directory ui/build/web 8080
```
