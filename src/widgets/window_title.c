#include "widgets/window_title.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ZurinWindow current_window = {0};

void window_title_init(int zurin_fd) {
  (void)zurin_fd;
  window_title_update();
}

void window_title_update(void) {
  zurin_free_window(&current_window);
  if (zurin_get_focused(-1, &current_window) != 0) {
    current_window.title = NULL;
  }
}

const char *window_title_get(void) {
  if (current_window.title)
    return current_window.title;
  return "";
}

void window_title_draw(ZbarRender *r, int x, int y, int max_width, int height) {
  (void)max_width;
  const char *title = window_title_get();
  if (!title || strlen(title) == 0)
    return;

  int cy = y + (height / 2) + 4;

  char display_buffer[64];
  const char *title_ptr = title;

  if (strlen(title) > 30) {
    if (current_window.app_id) {
      strncpy(display_buffer, current_window.app_id, 63);
      display_buffer[63] = '\0';
      if (display_buffer[0] >= 'a' && display_buffer[0] <= 'z') {
        display_buffer[0] = display_buffer[0] - 32;
      }
      title_ptr = display_buffer;
    } else {
      strncpy(display_buffer, title, 30);
      display_buffer[30] = '\0';
      title_ptr = display_buffer;
    }
  }

  render_text(r, x, cy, title_ptr, 0xFFCCCCCC);
}
