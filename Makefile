MOXY ?= ../moxy/build/moxy
HOST = $(shell uname -s)
.DEFAULT_GOAL := all
ifneq ($(filter MINGW% MSYS% UCRT% CLANG%,$(HOST)),)
MOXY_WINDOWS_TARGET ?= $(if $(filter CLANGARM64%,$(HOST)),aarch64-pc-windows-gnullvm,x86_64-pc-windows-gnu)
endif
include platform/svg/build.mk
include platform/web/build.mk

# build.prepare in moxy.yaml: the Rust and scene archives its ldflags link, built before
# ui or a project that depends on it builds. Silent when they are current.
.PHONY: native
native: $(MOXY_NATIVE_LIBS)
	@:

# ui.moxy.codes: static files in site/dist (see site/README.md)
.PHONY: site
site:
	$(MOXY) site/build.mxys

ifneq ($(MOXY_WINDOWS_TARGET),)
include platform/windows/ui.mk
else ifeq ($(HOST),Darwin)
.PHONY: all test testmacsurface testmacwindow
all: $(MOXY_NATIVE_LIBS)
	$(MOXY) build

test: $(MOXY_NATIVE_LIBS)
	$(MOXY) test

testmacsurface: all
	$(CC) -Wall -Wextra -fobjc-arc tests/macsurface.m build/debug/libmoxyui.a $(MOXY_NATIVE_LIBS) \
		-framework AppKit -framework CoreGraphics -framework Metal \
		-framework QuartzCore -framework CoreText -framework ImageIO -framework CoreVideo -framework Carbon -o build/macsurface
	./build/macsurface

testmacwindow: all
	$(CC) -Wall -Wextra -fobjc-arc tests/macwindow.m build/debug/libmoxyui.a $(MOXY_NATIVE_LIBS) \
		-framework AppKit -framework CoreGraphics -framework Metal \
		-framework QuartzCore -framework CoreText -framework ImageIO -framework CoreVideo -framework Carbon -o build/macwindow
	./build/macwindow
else ifeq ($(HOST),Linux)
include platform/linux/build.mk

OUT = $(MOXY_LINUX_OUT)
SOURCES = $(wildcard src/*.mxy)
NATIVE_SOURCES = $(wildcard platform/linux/*.c platform/linux/access/*.c platform/linux/x11/*.c)
ifeq ($(MOXY_WAYLAND),1)
NATIVE_SOURCES += $(wildcard platform/linux/wayland/*.c)
WAYLAND_PROTOCOLS_DIR ?= $(shell pkg-config --variable=pkgdatadir wayland-protocols)
WAYLAND_SCANNER ?= wayland-scanner
PROTOCOLS = activation background decoration foreign fractionalscale output shell textinput viewporter
ifneq ($(MOXY_KDE_BLUR_XML),)
PROTOCOLS += kdeblur
endif
PROTOCOL_HEADERS = $(addprefix $(OUT)/protocols/,$(addsuffix .h,$(PROTOCOLS))) $(OUT)/protocols/config.h
PROTOCOL_OBJECTS = $(addprefix $(OUT)/protocols/,$(addsuffix .o,$(PROTOCOLS)))
endif
NATIVE = $(patsubst platform/linux/%.c,$(OUT)/obj/%.o,$(NATIVE_SOURCES)) $(PROTOCOL_OBJECTS)
TESTS = $(patsubst tests/%.mxy,$(OUT)/tests/%,$(wildcard tests/*.mxy))

.PHONY: all platform test
all: $(OUT)/libmoxyui.a $(MOXY_NATIVE_LIBS)
platform: $(OUT)/libplatform.a $(MOXY_NATIVE_LIBS)

$(OUT)/libmoxyui.a: $(OUT)/moxyui.o $(NATIVE)
	$(RM) $@.tmp
	$(AR) rcs $@.tmp $^
	mv $@.tmp $@

$(OUT)/libplatform.a: $(NATIVE)
	$(RM) $@.tmp
	$(AR) rcs $@.tmp $^
	mv $@.tmp $@

$(OUT)/moxyui.c: $(SOURCES)
	@mkdir -p $(@D)
	$(MOXY) emit src/lib.mxy -o $@

$(OUT)/moxyui.o: $(OUT)/moxyui.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -c $< -o $@

$(OUT)/obj/%.o: platform/linux/%.c
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $(MOXY_UI_CFLAGS) -I$(OUT) -MMD -MP -c $< -o $@

ifeq ($(MOXY_WAYLAND),1)
define wayland_protocol
$(OUT)/protocols/$(1).h: $(if $(3),$(3),$(WAYLAND_PROTOCOLS_DIR))/$(2)
	@mkdir -p $$(@D)
	$(WAYLAND_SCANNER) client-header $$< $$@

$(OUT)/protocols/$(1).c: $(if $(3),$(3),$(WAYLAND_PROTOCOLS_DIR))/$(2)
	@mkdir -p $$(@D)
	$(WAYLAND_SCANNER) private-code $$< $$@
endef

$(eval $(call wayland_protocol,activation,staging/xdg-activation/xdg-activation-v1.xml))
$(eval $(call wayland_protocol,background,background.xml,platform/linux/wayland/protocols))
$(eval $(call wayland_protocol,decoration,unstable/xdg-decoration/xdg-decoration-unstable-v1.xml))
$(eval $(call wayland_protocol,foreign,unstable/xdg-foreign/xdg-foreign-unstable-v2.xml))
$(eval $(call wayland_protocol,fractionalscale,staging/fractional-scale/fractional-scale-v1.xml))
$(eval $(call wayland_protocol,output,unstable/xdg-output/xdg-output-unstable-v1.xml))
$(eval $(call wayland_protocol,shell,stable/xdg-shell/xdg-shell.xml))
$(eval $(call wayland_protocol,textinput,unstable/text-input/text-input-unstable-v3.xml))
$(eval $(call wayland_protocol,viewporter,stable/viewporter/viewporter.xml))
ifneq ($(MOXY_KDE_BLUR_XML),)
$(eval $(call wayland_protocol,kdeblur,blur.xml,$(KDE_WAYLAND_PROTOCOLS_DIR)))
endif

.PHONY: wayland-config
$(OUT)/protocols/config.h: wayland-config
	@mkdir -p $(@D)
	@printf '#define MOXY_KDE_BLUR %s\n' $(if $(MOXY_KDE_BLUR_XML),1,0) > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@
	@$(RM) $@.tmp

$(OUT)/protocols/%.o: $(OUT)/protocols/%.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 $(MOXY_UI_CFLAGS) -c $< -o $@

$(patsubst platform/linux/%.c,$(OUT)/obj/%.o,$(wildcard platform/linux/wayland/*.c)): $(PROTOCOL_HEADERS)
endif

$(OUT)/tests/%.c: tests/%.mxy $(SOURCES)
	@mkdir -p $(@D)
	$(MOXY) emit -Isrc $< -o $@

$(OUT)/tests/paintfills.c: tests/fixtures/paintscene.mxy
$(OUT)/tests/scenecore.c: $(wildcard platform/gpu/*.*)

$(OUT)/tests/%: $(OUT)/tests/%.c $(OUT)/libplatform.a $(MOXY_NATIVE_LIBS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $^ $(LDFLAGS) $(MOXY_UI_LIBS) -o $@

test: $(TESTS)
	@set -e; for test in $(TESTS); do printf '%s\n' "$$test"; "$$test"; done

-include $(NATIVE:.o=.d)
else
$(error No Moxy UI backend available for $(HOST))
endif
