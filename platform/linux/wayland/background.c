#include "index.h"

#include <string.h>

bool mx_wl_blur_supported(void) {
#if MOXY_KDE_BLUR
  if (mx_wl.kde_blur) return true;
#endif
  return mx_wl.background_blur;
}

#if MOXY_KDE_BLUR
static void clear_kde_blur(MxWlWindow *w) {
  if (!w->kde_blur) return;
  if (mx_wl.kde_blur) org_kde_kwin_blur_manager_unset(mx_wl.kde_blur, w->surface);
  g_clear_pointer(&w->kde_blur, org_kde_kwin_blur_release);
}
#endif

bool mx_wl_set_blur(MxWindow *window, bool enabled) {
  MxWlWindow *w = mx_wl_window(window);
  if (!enabled) {
    if (w->blurred && w->background)
      ext_background_effect_surface_v1_set_blur_region(w->background, NULL);
#if MOXY_KDE_BLUR
    clear_kde_blur(w);
#endif
    w->blurred = false;
    return true;
  }

  if (mx_wl.background_blur) {
    if (!w->background)
      w->background = ext_background_effect_manager_v1_get_background_effect(mx_wl.background, w->surface);
    if (!w->background) return false;
    struct wl_region *region = wl_compositor_create_region(mx_wl.compositor);
    if (!region) return false;
    // the compositor clips to the surface, including after a resize
    wl_region_add(region, 0, 0, INT32_MAX, INT32_MAX);
    ext_background_effect_surface_v1_set_blur_region(w->background, region);
    wl_region_destroy(region);
#if MOXY_KDE_BLUR
    clear_kde_blur(w);
#endif
  }
#if MOXY_KDE_BLUR
  else if (mx_wl.kde_blur) {
    if (!w->kde_blur) w->kde_blur = org_kde_kwin_blur_manager_create(mx_wl.kde_blur, w->surface);
    if (!w->kde_blur) return false;
    if (w->background) ext_background_effect_surface_v1_set_blur_region(w->background, NULL);
    org_kde_kwin_blur_commit(w->kde_blur);
  }
#endif
  else return false;

  w->blurred = true;
  return true;
}

void mx_wl_background_destroy(MxWlWindow *w) {
#if MOXY_KDE_BLUR
  clear_kde_blur(w);
#endif
  g_clear_pointer(&w->background, ext_background_effect_surface_v1_destroy);
}

static void refresh_windows(void) {
  for (guint i = 0; i < mx_wl.windows->len; i++) {
    MxWindow *window = mx_wl.windows->pdata[i];
    if (window->closing) continue;
    if (mx_wl_window(window)->blurred) mx_wl_set_blur(window, true);
    if (window->event) window->event(window->token, MX_GEOMETRY, 0, 0, 0, 0, 0, 0, NULL);
  }
}

static void background_capabilities(void *data, struct ext_background_effect_manager_v1 *manager,
                                    uint32_t flags) {
  (void)data; (void)manager;
  bool supported = (flags & EXT_BACKGROUND_EFFECT_MANAGER_V1_CAPABILITY_BLUR) != 0;
  if (mx_wl.background_blur == supported) return;
  mx_wl.background_blur = supported;
  refresh_windows();
}

static const struct ext_background_effect_manager_v1_listener background_listener = {
  .capabilities = background_capabilities,
};

void mx_wl_background_bind(struct wl_registry *registry, uint32_t name, const char *interface) {
  if (!mx_wl.background && !strcmp(interface, ext_background_effect_manager_v1_interface.name)) {
    mx_wl.background = wl_registry_bind(registry, name, &ext_background_effect_manager_v1_interface, 1);
    if (!mx_wl.background) return;
    mx_wl.background_name = name;
    ext_background_effect_manager_v1_add_listener(mx_wl.background, &background_listener, NULL);
  }
#if MOXY_KDE_BLUR
  else if (!mx_wl.kde_blur && !strcmp(interface, org_kde_kwin_blur_manager_interface.name)) {
    mx_wl.kde_blur = wl_registry_bind(registry, name, &org_kde_kwin_blur_manager_interface, 1);
    if (!mx_wl.kde_blur) return;
    mx_wl.kde_blur_name = name;
    if (!mx_wl.background_blur) refresh_windows();
  }
#endif
}

void mx_wl_background_remove(uint32_t name) {
  if (mx_wl.background && mx_wl.background_name == name) {
    mx_wl.background_blur = false;
    g_clear_pointer(&mx_wl.background, ext_background_effect_manager_v1_destroy);
    refresh_windows();
  }
#if MOXY_KDE_BLUR
  if (mx_wl.kde_blur && mx_wl.kde_blur_name == name) {
    g_clear_pointer(&mx_wl.kde_blur, org_kde_kwin_blur_manager_destroy);
    for (guint i = 0; i < mx_wl.windows->len; i++) clear_kde_blur(mx_wl_window(mx_wl.windows->pdata[i]));
    refresh_windows();
  }
#endif
}

void mx_wl_background_shutdown(void) {
  g_clear_pointer(&mx_wl.background, ext_background_effect_manager_v1_destroy);
#if MOXY_KDE_BLUR
  g_clear_pointer(&mx_wl.kde_blur, org_kde_kwin_blur_manager_destroy);
#endif
}
