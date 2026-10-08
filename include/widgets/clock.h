#ifndef ZBAR_WIDGETS_CLOCK_H
#define ZBAR_WIDGETS_CLOCK_H

#include "render.h"

// Initialize clock
void clock_init(void);

// Update time
void clock_update(void);

// Get current time string
const char *clock_get_time(void);
const char *clock_get_date(void);

// Get width
int clock_get_width(ZbarRender *r);

// Draw clock
void clock_draw(ZbarRender *r, int x, int y, int height);

// Handle click (toggle calendar)
// Returns 1 if redraw needed
int clock_click(int click_x, int start_x, int end_x);

bool clock_is_open(void);
void clock_close(void);
void clock_draw_calendar(ZbarRender *r, int x, int y, int width, int height);

#endif
