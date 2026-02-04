#ifndef ZBAR_WIDGET_H
#define ZBAR_WIDGET_H

#include "render.h"
#include <stdbool.h>

// Forward declaration
typedef struct Widget Widget;

// Widget callbacks
typedef int (*WidgetInitFn)(Widget *w);
typedef void (*WidgetCleanupFn)(Widget *w);
typedef void (*WidgetUpdateFn)(Widget *w);
typedef void (*WidgetDrawFn)(Widget *w, ZbarRender *r, int x, int y,
                             int height);
typedef int (*WidgetClickFn)(Widget *w, int click_x, int start_x, int end_x);
typedef int (*WidgetGetWidthFn)(Widget *w);

// Widget interface
struct Widget {
  const char *name;
  int x;     // Current x position (set during draw)
  int width; // Current width
  int height;
  bool visible;
  bool needs_update;
  void *data; // Widget-specific data

  // Callbacks
  WidgetInitFn init;
  WidgetCleanupFn cleanup;
  WidgetUpdateFn update;
  WidgetDrawFn draw;
  WidgetClickFn click;
  WidgetGetWidthFn get_width;
};

// Widget registry
#define MAX_WIDGETS 16

typedef struct {
  Widget *widgets[MAX_WIDGETS];
  int count;
} WidgetRegistry;

// Global registry
extern WidgetRegistry widget_registry;

// Widget management
void widget_registry_init(void);
void widget_registry_cleanup(void);
int widget_register(Widget *w);
void widget_unregister(Widget *w);

// Widget operations
void widgets_update_all(void);
void widgets_draw_all(ZbarRender *r, int x, int y, int height, int direction);
int widgets_handle_click(int click_x, int click_y);

// Helper macro to create widget
#define WIDGET_DEF(widget_name, init_fn, cleanup_fn, update_fn, draw_fn,       \
                   click_fn, width_fn)                                         \
  (Widget) {                                                                   \
    .name = widget_name, .visible = true, .init = init_fn,                     \
    .cleanup = cleanup_fn, .update = update_fn, .draw = draw_fn,               \
    .click = click_fn, .get_width = width_fn                                   \
  }

#endif
