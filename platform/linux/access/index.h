#ifndef MOXY_UI_LINUX_ACCESS_H
#define MOXY_UI_LINUX_ACCESS_H

#include "../window.h"
#include <atspi/atspi-constants.h>
#include <gio/gio.h>

#define MX_ATSPI "org.a11y.atspi."
#define MX_AX_ROOT "/org/a11y/atspi/accessible/root"
#define MX_AX_CACHE "/org/a11y/atspi/cache"
#define MX_AX_NULL "/org/a11y/atspi/null"
#define MX_AX_ITEM "((so)(so)(so)iiassusau)"

enum { MX_AX_APP = 128, MX_AX_WINDOW };

typedef struct {
  long from, to;
  float left, top, right, bottom;
} MxAxCell;

typedef struct MxAxNode {
  struct MxAxNode *parent;
  GPtrArray *children;
  GPtrArray *next;
  GHashTable *ids;
  GArray *text_cells;
  char *id, *path, *name, *value;
  int role, token;
  long anchor, caret;
  float rect[4];
  guint registrations[4];
  bool focused, focusable, disabled, shown, seen;
} MxAxNode;

static inline bool mx_ax_showing(const MxAxNode *node) {
  for (; node; node = node->parent) {
    if (!node->shown) return false;
  }
  return true;
}

typedef struct {
  GMainContext *context;
  GCancellable *cancel;
  GDBusConnection *bus;
  GDBusNodeInfo *schema;
  GHashTable *paths, *windows;
  MxAxNode *root;
  char *desktop_bus, *desktop_path;
  guint generation, next_id, cache;
  gint app_id;
} MxAxBridge;

extern MxAxBridge *mx_ax;
extern const GDBusInterfaceVTable mx_ax_vtable;

void mx_ax_start(void);
void mx_ax_stop(void);
GMainContext *mx_ax_context(void);
void mx_ax_pump(void);
void mx_ax_add_window(MxWindow *window);
void mx_ax_remove_window(int token);
void mx_ax_window_state(int token, bool focused, bool shown);
void mx_ax_window_title(int token, const char *title);
void mx_ax_register_all(void);
void mx_ax_register(MxAxNode *node);
void mx_ax_unregister(MxAxNode *node);
void mx_ax_tree_free(void);
void mx_ax_signal(const char *path, const char *interface, const char *name, GVariant *payload);
void mx_ax_event(MxAxNode *node, const char *interface, const char *event, const char *detail,
                 int first, int second, GVariant *value);
unsigned mx_ax_role(MxAxNode *node);
GVariant *mx_ax_ref(MxAxNode *node);
GVariant *mx_ax_cache_item(MxAxNode *node);
const char *const *mx_ax_interfaces(MxAxNode *node);
bool mx_ax_action(MxAxNode *node, int command, const char *text, long start, long end);
void mx_ax_extents(MxAxNode *node, unsigned coord, int *rect);
GVariant *mx_ax_component(MxAxNode *node, const char *method, GVariant *args);
void mx_ax_collect_line(GArray **cells, long start, long end, float x, float y, float height,
  float cx, float cy, float cw, float ch, const char *text, void *shape);
GVariant *mx_ax_text_geometry(MxAxNode *node, const char *method, GVariant *args, int count);
GVariant *mx_ax_text(MxAxNode *node, const char *method, GVariant *args);
GVariant *mx_ax_edit(MxAxNode *node, const char *method, GVariant *args);
int mx_ax_count(const char *text);
int mx_ax_char_at_byte(const char *text, long offset);

#endif
