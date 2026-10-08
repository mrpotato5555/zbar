#include "tooltip.h"
#include <stdio.h>
#include <string.h>

typedef struct {
  char text[TOOLTIP_MAX_LEN];
  int region_x;
  int region_y;
  int region_w;
  int region_h;
  int hover_time_ms;
  bool active;
  bool visible;
} TooltipState;

static TooltipState tooltip = {0};

void tooltip_set(const char *text, int x, int y, int width, int height) {
  if (!text || strlen(text) == 0) {
    tooltip.active = false;
    tooltip.visible = false;
    return;
  }

  snprintf(tooltip.text, TOOLTIP_MAX_LEN, "%s", text);
  tooltip.region_x = x;
  tooltip.region_y = y;
  tooltip.region_w = width;
  tooltip.region_h = height;
  tooltip.active = true;
}

void tooltip_clear(void) {
  tooltip.active = false;
  tooltip.visible = false;
  tooltip.hover_time_ms = 0;
  tooltip.text[0] = '\0';
}

void tooltip_update(int mouse_x, int mouse_y, int elapsed_ms) {
  if (!tooltip.active) {
    tooltip.visible = false;
    tooltip.hover_time_ms = 0;
    return;
  }

  // Check if mouse is in region
  bool in_region = (mouse_x >= tooltip.region_x &&
                    mouse_x <= tooltip.region_x + tooltip.region_w &&
                    mouse_y >= tooltip.region_y &&
                    mouse_y <= tooltip.region_y + tooltip.region_h);

  if (in_region) {
    tooltip.hover_time_ms += elapsed_ms;
    if (tooltip.hover_time_ms >= TOOLTIP_DELAY_MS) {
      tooltip.visible = true;
    }
  } else {
    tooltip.hover_time_ms = 0;
    tooltip.visible = false;
  }
}

void tooltip_draw(ZbarRender *r) {
  if (!tooltip.visible || tooltip.text[0] == '\0') {
    return;
  }

  // Size the box from the measured text width.
  int text_w = render_text_width(r, tooltip.text);
  int tooltip_w = text_w + (TOOLTIP_PADDING * 2);
  int tooltip_h = TOOLTIP_BOX_HEIGHT;

  // Position below the widget region
  int tooltip_x = tooltip.region_x + (tooltip.region_w / 2) - (tooltip_w / 2);
  int tooltip_y = tooltip.region_y + tooltip.region_h + 5;

  // Keep the box inside the surface.
  if (tooltip_x < 0)
    tooltip_x = 0;
  if (tooltip_x + tooltip_w > r->width)
    tooltip_x = r->width - tooltip_w;
  if (tooltip_x < 0 || tooltip_y + tooltip_h > r->height)
    return;

  // Draw background
  render_rect(r, tooltip_x, tooltip_y, tooltip_w, tooltip_h, 0xFF1e1e2e);
  render_rect_outline(r, tooltip_x, tooltip_y, tooltip_w, tooltip_h, 0xFF888888,
                      1);

  // Draw text
  render_text(r, tooltip_x + TOOLTIP_PADDING,
              tooltip_y + TOOLTIP_PADDING + 12, tooltip.text, 0xFFFFFFFF);
}

bool tooltip_is_visible(void) { return tooltip.visible; }

const char *tooltip_get_text(void) { return tooltip.text; }

int tooltip_required_height(void) {
  if (!tooltip.visible || tooltip.text[0] == '\0')
    return 0;
  return TOOLTIP_BOX_HEIGHT + 5; // box plus the gap below the bar
}
