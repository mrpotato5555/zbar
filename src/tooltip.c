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

  // Calculate tooltip size based on text
  int text_len = strlen(tooltip.text);
  int tooltip_w =
      (text_len * 7) + (TOOLTIP_PADDING * 2); // Rough char width estimate
  int tooltip_h = 20 + (TOOLTIP_PADDING * 2);

  // Position below the widget region
  int tooltip_x = tooltip.region_x + (tooltip.region_w / 2) - (tooltip_w / 2);
  int tooltip_y = tooltip.region_y + tooltip.region_h + 5;

  // Draw background
  render_rect(r, tooltip_x, tooltip_y, tooltip_w, tooltip_h, 0xE01e1e2e);
  render_rect_outline(r, tooltip_x, tooltip_y, tooltip_w, tooltip_h, 0xFF888888,
                      1);

  // Draw text
  render_text(r, tooltip_x + TOOLTIP_PADDING, tooltip_y + TOOLTIP_PADDING + 12,
              tooltip.text, 0xFFFFFFFF);
}

bool tooltip_is_visible(void) { return tooltip.visible; }
