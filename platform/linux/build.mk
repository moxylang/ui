MOXY_WAYLAND ?= 1
MOXY_LINUX_OUT = build/linux
MOXY_UI_PACKAGES = x11 xrender xcursor xrandr xkbcommon gdk-pixbuf-2.0 atspi-2 gio-2.0
ifeq ($(MOXY_WAYLAND),1)
MOXY_UI_PACKAGES += wayland-client wayland-cursor
KDE_WAYLAND_PROTOCOLS_DIR ?= /usr/share/plasma-wayland-protocols
MOXY_KDE_BLUR_XML = $(wildcard $(KDE_WAYLAND_PROTOCOLS_DIR)/blur.xml)
else
MOXY_LINUX_OUT = build/linux-x11
endif
MOXY_UI_CFLAGS = -DMOXY_WAYLAND=$(MOXY_WAYLAND) $(shell pkg-config --cflags $(MOXY_UI_PACKAGES))
MOXY_UI_LIBS = $(shell pkg-config --libs $(MOXY_UI_PACKAGES)) -lm -pthread
