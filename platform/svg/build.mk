CARGO ?= cargo
MOXY_UI_ROOT ?= .
MOXY_SVG_DIR = $(MOXY_UI_ROOT)/platform/svg
MOXY_SVG_BUILD = $(MOXY_UI_ROOT)/build/svg
ifneq ($(MOXY_WINDOWS_TARGET),)
MOXY_SVG_TARGET = --target $(MOXY_WINDOWS_TARGET)
MOXY_SVG_LIB = $(MOXY_SVG_BUILD)/$(MOXY_WINDOWS_TARGET)/release/libmoxysvg.a
else
MOXY_SVG_LIB = $(MOXY_SVG_BUILD)/release/libmoxysvg.a
endif
MOXY_SCENE_SOURCE = $(MOXY_UI_ROOT)/platform/gpu/scene.mxy
MOXY_SCENE_LIB = $(dir $(MOXY_SVG_LIB))libmoxyscene.a
MOXY_SCENE_OBJECT = $(dir $(MOXY_SCENE_LIB))scene.o
MOXY_ASSET_SOURCE = $(MOXY_SVG_DIR)/cache.mxy
MOXY_ASSET_OBJECT = $(dir $(MOXY_SCENE_LIB))assetcache.o
MOXY_NATIVE_LIBS = $(MOXY_SVG_LIB) $(MOXY_SCENE_LIB)

$(MOXY_SVG_LIB): $(MOXY_SVG_DIR)/Cargo.toml $(MOXY_SVG_DIR)/Cargo.lock $(wildcard $(MOXY_SVG_DIR)/src/*.rs $(MOXY_SVG_DIR)/src/access/*.rs $(MOXY_SVG_DIR)/src/render/*.rs) \
	$(wildcard $(MOXY_UI_ROOT)/platform/wgpu/Cargo.toml $(MOXY_UI_ROOT)/platform/wgpu/src/*.* $(MOXY_UI_ROOT)/platform/wgpu/src/text/*.rs $(MOXY_UI_ROOT)/platform/wgpu/src/text/dwrite/*.rs $(MOXY_UI_ROOT)/platform/wgpu/src/render/*.rs)
	$(CARGO) build --release --locked $(MOXY_SVG_TARGET) --target-dir "$(MOXY_SVG_BUILD)" --manifest-path "$(MOXY_SVG_DIR)/Cargo.toml"
	@touch "$@" # cargo leaves it alone when a change doesn't reach this target, and make would ask again

$(MOXY_SCENE_LIB): $(MOXY_SCENE_OBJECT) $(MOXY_ASSET_OBJECT)
	$(if $(MOXY_WINDOWS_TARGET),$(WINDOWS_AR),$(AR)) rcs $@ $^

$(MOXY_SCENE_OBJECT): $(MOXY_SCENE_SOURCE) $(wildcard $(MOXY_UI_ROOT)/platform/gpu/*.*)
	@mkdir -p $(@D)
	$(MOXY) emit $< -o $(@D)/scene.c
	$(if $(MOXY_WINDOWS_TARGET),$(WINDOWS_CC),$(CC)) $(CPPFLAGS) $(CFLAGS) -O2 -std=c11 -c $(@D)/scene.c -o $@

$(MOXY_ASSET_OBJECT): $(MOXY_ASSET_SOURCE) $(MOXY_UI_ROOT)/src/workerthreads.mxy
	@mkdir -p $(@D)
	$(MOXY) emit $< -o $(@D)/assetcache.c
	$(if $(MOXY_WINDOWS_TARGET),$(WINDOWS_CC),$(CC)) $(CPPFLAGS) $(CFLAGS) -O2 -std=c11 -c $(@D)/assetcache.c -o $@
