#include "widget.h"
#include <stdlib.h>
#include <string.h>

// Global widget registry
WidgetRegistry widget_registry = {0};

void widget_registry_init(void) {
  memset(&widget_registry, 0, sizeof(widget_registry));
}

void widget_registry_cleanup(void) {
  for (int i = 0; i < widget_registry.count; i++) {
    Widget *w = widget_registry.widgets[i];
    if (w && w->cleanup) {
      w->cleanup(w);
    }
  }
  widget_registry.count = 0;
}

int widget_register(Widget *w) {
  if (widget_registry.count >= MAX_WIDGETS) {
    return -1;
  }

  widget_registry.widgets[widget_registry.count++] = w;

  if (w->init) {
    return w->init(w);
  }
  return 0;
}

void widget_unregister(Widget *w) {
  for (int i = 0; i < widget_registry.count; i++) {
    if (widget_registry.widgets[i] == w) {
      if (w->cleanup) {
        w->cleanup(w);
      }
      // Shift remaining widgets
      for (int j = i; j < widget_registry.count - 1; j++) {
        widget_registry.widgets[j] = widget_registry.widgets[j + 1];
      }
      widget_registry.count--;
      return;
    }
  }
}

void widgets_update_all(void) {
  for (int i = 0; i < widget_registry.count; i++) {
    Widget *w = widget_registry.widgets[i];
    if (w && w->visible && w->update) {
      w->update(w);
    }
  }
}

void widgets_draw_all(ZbarRender *r, int x, int y, int height, int direction) {
  // direction: 1 = left-to-right, -1 = right-to-left
  int pos = x;

  for (int i = 0; i < widget_registry.count; i++) {
    Widget *w = widget_registry.widgets[i];
    if (!w || !w->visible)
      continue;

    int width = 0;
    if (w->get_width) {
      width = w->get_width(w);
    }

    if (direction < 0) {
      pos -= width;
    }

    w->x = pos;
    w->width = width;
    w->height = height;

    if (w->draw) {
      w->draw(w, r, pos, y, height);
    }

    if (direction > 0) {
      pos += width + 15; // spacing
    } else {
      pos -= 15; // spacing
    }
  }
}

int widgets_handle_click(int click_x, int click_y) {
  (void)click_y;

  for (int i = 0; i < widget_registry.count; i++) {
    Widget *w = widget_registry.widgets[i];
    if (!w || !w->visible)
      continue;

    if (click_x >= w->x && click_x <= w->x + w->width) {
      if (w->click) {
        return w->click(w, click_x, w->x, w->x + w->width);
      }
    }
  }
  return 0;
}
