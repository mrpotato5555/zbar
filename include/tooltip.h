#ifndef ZBAR_TOOLTIP_H
#define ZBAR_TOOLTIP_H

#include "render.h"
#include <stdbool.h>

// Tooltip configuration
#define TOOLTIP_DELAY_MS 500
#define TOOLTIP_PADDING 8
#define TOOLTIP_MAX_LEN 128
#define TOOLTIP_BOX_HEIGHT 36 // text line + 2 * padding

// Set tooltip for a widget region
void tooltip_set(const char *text, int x, int y, int width, int height);

// Clear tooltip
void tooltip_clear(void);

// Check if mouse is in tooltip region and update state
void tooltip_update(int mouse_x, int mouse_y, int elapsed_ms);

// Draw tooltip if visible
void tooltip_draw(ZbarRender *r);

// Is tooltip currently visible?
bool tooltip_is_visible(void);

// Current tooltip text ("" when none)
const char *tooltip_get_text(void);

// Height needed below the bar while the tooltip is visible (0 otherwise)
int tooltip_required_height(void);

#endif
