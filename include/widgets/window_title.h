#ifndef ZBAR_WIDGETS_WINDOW_TITLE_H
#define ZBAR_WIDGETS_WINDOW_TITLE_H

#include "ipc.h"
#include "render.h"

// Init
void window_title_init(int zurin_fd);

// Update from socket
void window_title_update(void);

// Draw
void window_title_draw(ZbarRender *r, int x, int y, int max_width, int height);

// Get current title
const char *window_title_get(void);

#endif
