#ifndef ZBAR_WIDGETS_WORKSPACES_H
#define ZBAR_WIDGETS_WORKSPACES_H

#include "bar.h"
#include "ipc.h"
#include "render.h"

// Initialize workspaces widget
void workspaces_init(int zurin_fd);

// Update workspaces data
void workspaces_update(void);

// Draw workspaces
void workspaces_draw(ZbarRender *r, int x, int y, int height);

// Handle click on workspaces area
// Returns workspace number if clicked, 0 otherwise
int workspaces_click(int click_x, int start_x, int end_x);

// Get desired width of the widget
int workspaces_get_width(void);

#endif
