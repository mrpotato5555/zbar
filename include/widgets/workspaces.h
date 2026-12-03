#ifndef ZBAR_WIDGETS_WORKSPACES_H
#define ZBAR_WIDGETS_WORKSPACES_H

#include "bar.h"
#include "ipc.h"
#include "render.h"
#include <stdint.h>

// Initialize workspaces widget
void workspaces_init(int zurin_fd);

// Update workspaces data
void workspaces_update(void);

// fd of the zurin event subscription, or -1 when only polling is available
int workspaces_poll_fd(void);

// Drain the event subscription and refresh the cached list on any event
void workspaces_handle_events(void);

// Monotonic counter bumped when the drawn state changes
uint32_t workspaces_get_version(void);

// Draw workspaces
void workspaces_draw(ZbarRender *r, int x, int y, int height);

// Handle click on workspaces area
// Returns workspace number if clicked, 0 otherwise
int workspaces_click(int click_x, int start_x, int end_x);

// Get desired width of the widget
int workspaces_get_width(void);

#endif
