#ifndef ZBAR_WIDGETS_VOLUME_H
#define ZBAR_WIDGETS_VOLUME_H

#include "render.h"
#include <poll.h>

// Init
int volume_init(void);
void volume_cleanup(void);

// Getters
int volume_get(void);
int volume_is_muted(void);

// Update from system
void volume_update(void);

// Read ends of the in-flight pactl queries, for the bar's poll() set
int volume_fill_pollfds(struct pollfd *fds, int max);
// Drain query output and completion (once per event-loop iteration)
void volume_poll(void);

// Get width
int volume_get_width(void);

// Handle click
// Returns 1 if redraw needed
int volume_click(int click_x, int start_x, int end_x);

// Draw
void volume_draw(ZbarRender *r, int x, int y, int height);

// Control
void volume_toggle_mute(void);
void volume_set(int value);

bool volume_is_open(void);
void volume_close(void);
void volume_draw_slider(ZbarRender *r, int x, int y, int width, int height);
void volume_slider_click(int x, int y, int slider_x, int slider_width);

// Scroll control (delta: positive = up/louder, negative = down/quieter)
void volume_scroll(int delta);

#endif
