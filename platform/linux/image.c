#include "../svg/assets.h"
#include "../platform.h"

#include <gdk-pixbuf/gdk-pixbuf.h>

void mx_decode_image(const char *path, MxAssetPixels emit, void *context) {
  int w = 0, h = 0;
  if (!gdk_pixbuf_get_file_info(path, &w, &h)) return;
  GdkPixbuf *source = (w > 4096 || h > 4096)
    ? gdk_pixbuf_new_from_file_at_scale(path, 4096, 4096, TRUE, NULL)
    : gdk_pixbuf_new_from_file(path, NULL);
  if (!source) return;
  GdkPixbuf *image = gdk_pixbuf_apply_embedded_orientation(source);
  g_object_unref(source);
  if (!image) return;
  emit(context, gdk_pixbuf_read_pixels(image), gdk_pixbuf_get_width(image),
    gdk_pixbuf_get_height(image), gdk_pixbuf_get_rowstride(image), gdk_pixbuf_get_n_channels(image));
  g_object_unref(image);
}

int mxr_image(void *frame, const char *path, const MxSurfacePaint *paint, double time, double *delay);

int mxp_image(void *frame, const char *path, const MxSurfacePaint *paint, double time, double *delay) {
  return mxr_image(frame, path, paint, time, delay);
}

