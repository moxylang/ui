#include "index.h"

static void parent_handle(void *data, struct zxdg_exported_v2 *exported, const char *handle) {
  (void)exported;
  MxWlWindow *window = data;
  g_free(window->portal_parent);
  window->portal_parent = *handle ? g_strdup_printf("wayland:%s", handle) : g_strdup("");
  int request = window->prompt;
  window->prompt = 0;
  if (request) mx_prompt_ready(request, window->portal_parent);
}

static const struct zxdg_exported_v2_listener listener = {.handle = parent_handle};

void mx_wl_prompt_parent(MxWindow *window, int request) {
  MxWlWindow *w = mx_wl_window(window);
  if (w->portal_parent || !mx_wl.exporter) {
    mx_prompt_ready(request, w->portal_parent ? w->portal_parent : "");
    return;
  }
  w->prompt = request;
  if (w->exported) return;
  w->exported = zxdg_exporter_v2_export_toplevel(mx_wl.exporter, w->surface);
  if (!w->exported) {
    w->prompt = 0;
    mx_prompt_ready(request, "");
    return;
  }
  zxdg_exported_v2_add_listener(w->exported, &listener, w);
  mx_wl_flush();
}
