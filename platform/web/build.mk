ZIG ?= zig
WEB_ROOT ?= .
WEB_OUT ?= build/web
WEB_TARGET ?= webtest
WEB_SOURCE ?= tests/fixtures/webpaint.mxy
WEB_PAGE ?= tests/fixtures/webpaint.html
WEB_SCRIPT ?= tests/fixtures/webpaint.js
WEB_DEPS ?= tests/fixtures/paintscene.mxy
WEB_FONT ?= tests/assets/fixture.ttf
WEB_ASSETS ?= tests/assets/pixel.png tests/assets/vector.svg
WEB_RUST_DIR = $(WEB_ROOT)/build/web/rust
WEB_RUST = $(WEB_RUST_DIR)/wasm32-wasip1/release/libmoxyweb.a
WEB_PLATFORM = $(WEB_ROOT)/platform/web
WEB_WGPU = $(WEB_ROOT)/platform/wgpu
WEB_C = $(WEB_PLATFORM)/frame.c $(WEB_OUT)/scene.c $(WEB_OUT)/assetcache.c $(WEB_EXTRA_C)
ifdef WEB_APP
WEB_C += $(WEB_PLATFORM)/app.c $(WEB_PLATFORM)/unsupported.c
WEB_CFLAGS += -DMX_WEB_APP
WEB_DEPS += $(WEB_PLATFORM)/app.mxy
WEB_INCLUDES += -I$(WEB_PLATFORM)
WEB_APP_JS = $(addprefix $(WEB_OUT)/,window.js threads.js thread.js fileprompt.js files.js clipboard.js)
$(WEB_TARGET): $(WEB_APP_JS)

$(WEB_APP_JS): $(WEB_OUT)/%.js: $(WEB_PLATFORM)/%.js
	@mkdir -p $(@D)
	cp $< $@
endif
WEB_CORE = $(wildcard $(WEB_PLATFORM)/src/*.rs) $(WEB_WGPU)/src/render/instance.rs \
	$(WEB_WGPU)/src/render/shape.rs $(WEB_WGPU)/src/render/glyph_atlas.rs \
	$(WEB_WGPU)/src/render/texturecache.rs $(WEB_WGPU)/src/render/surfacecache.rs \
	$(WEB_WGPU)/src/layers.rs $(wildcard $(WEB_WGPU)/src/text/*.rs) \
	$(addprefix $(WEB_ROOT)/platform/svg/src/,animation.rs bidi.rs clipboard.rs svgraster.rs word.rs)
WEB_UI = $(wildcard $(WEB_ROOT)/src/*.mxy)

.PHONY: $(WEB_TARGET)
$(WEB_TARGET): $(WEB_OUT)/paint.wasm $(WEB_OUT)/scene.wgsl $(WEB_OUT)/lcd.wgsl $(WEB_OUT)/renderer.js \
	$(WEB_OUT)/wasm.js $(WEB_OUT)/index.html $(WEB_OUT)/app.js $(WEB_OUT)/font.ttf

ifdef WEB_ASSETS
$(WEB_TARGET): $(addprefix $(WEB_OUT)/,$(WEB_ASSETS))

$(addprefix $(WEB_OUT)/,$(WEB_ASSETS)): $(WEB_OUT)/%: %
	@mkdir -p $(@D)
	cp $< $@
endif

ifdef WEB_FONT_LICENSE
$(WEB_TARGET): $(WEB_OUT)/font-license.txt

$(WEB_OUT)/font-license.txt: $(WEB_FONT_LICENSE)
	@mkdir -p $(@D)
	cp $< $@
endif

$(WEB_OUT)/font.ttf: $(WEB_FONT)
	@mkdir -p $(@D)
	cp $< $@

$(WEB_RUST): $(WEB_CORE) $(WEB_PLATFORM)/Cargo.toml $(WEB_PLATFORM)/Cargo.lock
	$(CARGO) build --release --locked --target wasm32-wasip1 --target-dir "$(WEB_RUST_DIR)" \
		--manifest-path $(WEB_PLATFORM)/Cargo.toml

ifeq ($(WEB_THREADS),1)
WEB_RUST_THREADS = $(WEB_RUST_DIR)/wasm32-wasip1-threads/release/libmoxyweb.a
$(WEB_TARGET): $(WEB_OUT)/paint-threaded.wasm $(WEB_OUT)/windowworker.js

$(WEB_RUST_THREADS): $(WEB_CORE) $(WEB_PLATFORM)/Cargo.toml $(WEB_PLATFORM)/Cargo.lock
	$(CARGO) build --release --locked --target wasm32-wasip1-threads \
		--target-dir "$(WEB_RUST_DIR)" --manifest-path $(WEB_PLATFORM)/Cargo.toml

$(WEB_OUT)/paint-threaded.wasm: $(WEB_OUT)/paint.c $(WEB_C) $(WEB_RUST_THREADS) $(WEB_PLATFORM)/frame.h $(WEB_ROOT)/platform/platform.h
	"$(WASI_SDK)/bin/clang" --target=wasm32-wasip1-threads -pthread -mexec-model=reactor \
		-Oz -ffunction-sections -fdata-sections $(WEB_CFLAGS) -DMX_WEB_THREADS \
		-Wl,--import-memory,--export-memory,--initial-memory=2097152,--max-memory=268435456 $(filter-out %.h,$^) -o $@

$(WEB_OUT)/windowworker.js: $(WEB_PLATFORM)/windowworker.js
	@mkdir -p $(@D)
	cp $< $@
endif

$(WEB_OUT)/paint.c: $(WEB_SOURCE) $(WEB_DEPS) $(WEB_UI)
	@mkdir -p $(@D)
	$(MOXY) emit -I$(WEB_ROOT)/src $(WEB_INCLUDES) $< -o $@

$(WEB_OUT)/scene.c: $(WEB_ROOT)/platform/gpu/scene.mxy $(wildcard $(WEB_ROOT)/platform/gpu/*.*)
	@mkdir -p $(@D)
	$(MOXY) emit $< -o $@

$(WEB_OUT)/assetcache.c: $(WEB_PLATFORM)/assetcache.mxy $(WEB_ROOT)/src/utf8.mxy
	@mkdir -p $(@D)
	$(MOXY) emit $< -o $@

$(WEB_OUT)/paint.wasm: $(WEB_OUT)/paint.c $(WEB_C) $(WEB_RUST) $(WEB_PLATFORM)/frame.h $(WEB_ROOT)/platform/platform.h
	$(ZIG) cc -target wasm32-wasi -mexec-model=reactor -Oz -ffunction-sections -fdata-sections $(WEB_CFLAGS) $(filter-out %.h,$^) -o $@

$(WEB_OUT)/%.wgsl: $(WEB_WGPU)/src/%.wgsl
	@mkdir -p $(@D)
	cp $< $@

$(WEB_OUT)/renderer.js: $(WEB_PLATFORM)/renderer.js
	@mkdir -p $(@D)
	cp $< $@

$(WEB_OUT)/wasm.js: $(WEB_PLATFORM)/wasm.js
	@mkdir -p $(@D)
	cp $< $@

$(WEB_OUT)/index.html: $(WEB_PAGE)
	@mkdir -p $(@D)
	cp $< $@

$(WEB_OUT)/app.js: $(WEB_SCRIPT)
	@mkdir -p $(@D)
	cp $< $@
