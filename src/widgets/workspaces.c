#include "widgets/workspaces.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static ZurinWorkspaceList workspaces = {0};
static uint32_t workspaces_version = 0;

/* Event subscription to zurin.sock: a workspace change pushes an event
 * instead of being discovered by polling `workspaces` every 100 ms. */
static int sub_fd = -1;
static char sub_buf[4096];
static size_t sub_len = 0;

static void subscribe_events(void) {
  if (sub_fd >= 0)
    return;

  int fd = zurin_connect();
  if (fd < 0)
    return;

  char *reply = zurin_command(fd, "subscribe workspace open close move");
  if (!reply || strncmp(reply, "OK", 2) != 0) {
    free(reply);
    close(fd);
    return;
  }
  free(reply);

  int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0)
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  sub_fd = fd;
}

void workspaces_init(int zurin_fd) {
  (void)zurin_fd;
  subscribe_events();
  workspaces_update();
}

int workspaces_poll_fd(void) { return sub_fd; }

void workspaces_handle_events(void) {
  if (sub_fd < 0)
    return;

  int events = 0;
  for (;;) {
    if (sub_len + 1 >= sizeof(sub_buf)) {
      /* No newline in a full buffer: drop the partial line rather than
       * growing without bound. */
      sub_len = 0;
    }
    ssize_t n =
        recv(sub_fd, sub_buf + sub_len, sizeof(sub_buf) - 1 - sub_len, 0);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK)
        break;
      close(sub_fd);
      sub_fd = -1;
      break;
    }
    if (n == 0) {
      close(sub_fd);
      sub_fd = -1;
      break;
    }
    sub_len += (size_t)n;
    sub_buf[sub_len] = '\0';
    if (memchr(sub_buf, '\n', sub_len)) {
      events = 1;
      sub_len = 0; /* all subscribed events invalidate the cached list */
    }
  }

  if (events)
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
