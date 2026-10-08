#include "widgets/workspaces.h"

static ZurinWorkspaceList workspaces = {0};
static uint32_t workspaces_version = 0;

void workspaces_init(int zurin_fd) {
  (void)zurin_fd;
  workspaces_update();
}

void workspaces_update(void) {
  ZurinWorkspaceList new_list = {0};

  if (zurin_get_workspaces(-1, &new_list) == 0) {
    bool new_has_active = false;
    for (int i = 0; i < new_list.count; i++) {
      if (new_list.items[i].active) {
        new_has_active = true;
        break;
      }
    }

    if (!new_has_active && workspaces.count > 0) {
      zurin_free_workspaces(&new_list);
      return;
    }

    // Only bump the version when the drawn state (id + active flag)
    // actually changes, so an idle bar can skip the redraw.
    bool changed = new_list.count != workspaces.count;
    if (!changed) {
      for (int i = 0; i < new_list.count; i++) {
        if (new_list.items[i].id != workspaces.items[i].id ||
            new_list.items[i].active != workspaces.items[i].active) {
          changed = true;
          break;
        }
      }
    }

    zurin_free_workspaces(&workspaces);
    workspaces = new_list;

    if (changed)
      workspaces_version++;
  }
}

uint32_t workspaces_get_version(void) { return workspaces_version; }

void workspaces_draw(ZbarRender *r, int x, int y, int height) {
  int count = 10;
  int radius = 5;
  int gap = 15;
  int cy = y + height / 2;
  int cx = x + radius;

  for (int i = 1; i <= count; i++) {
    bool is_active = false;
    for (int j = 0; j < workspaces.count; j++) {
      if (workspaces.items[j].id == i && workspaces.items[j].active) {
        is_active = true;
        break;
      }
    }
    uint32_t color = 0xFFFFFFFF;
    if (is_active)
      render_circle(r, cx, cy, radius, color, true);
    else
      render_circle(r, cx, cy, radius, color, false);
    cx += radius * 2 + gap;
  }
}

int workspaces_get_width(void) {
  int count = 10;
  int radius = 5;
  int gap = 15;
  return count * (radius * 2 + gap) - gap;
}

int workspaces_click(int click_x, int start_x, int end_x) {
  (void)end_x;
  int count = 10;
  int radius = 5;
  int gap = 15;
  int item_width = radius * 2 + gap;
  int rx = click_x - start_x;
  if (rx < 0)
    return 0;
  int index = rx / item_width;
  if (index >= 0 && index < count) {
    int id = index + 1;
    zurin_set_workspace(-1, id);
    return id;
  }
  return 0;
}
