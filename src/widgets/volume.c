#include "widgets/volume.h"
#include "proc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int current_volume = 0;
static int is_muted = 0;

/* pactl queries run through ZbarProc (non-blocking read side integrated in
 * the bar's poll loop). The old popen() blocked the UI thread for the whole
 * round-trip whenever the bar refreshed. */
static ZbarProc volume_proc;
static ZbarProc mute_proc;

static void volume_query_done(ZbarProc *p, void *user_data) {
  (void)user_data;
  char *pct = strstr(p->buf, "/");
  if (pct) {
    pct++;
    while (*pct == ' ')
      pct++;
    current_volume = atoi(pct);
  }
}

static void mute_query_done(ZbarProc *p, void *user_data) {
  (void)user_data;
  is_muted = strstr(p->buf, "yes") != NULL;
}

// Run a pactl command in the background: volume changes are reflected
// locally (optimistic update) so the event loop never waits on it.
static void spawn_pactl(char *const argv[]) {
  if (proc_spawn_detached(argv) != 0)
    fprintf(stderr, "zbar: failed to run %s\n", argv[0]);
}

static void pactl_set_volume(int value) {
  char vol_buf[16];
  snprintf(vol_buf, sizeof(vol_buf), "%d%%", value);
  char *argv[] = {"pactl",          "set-sink-volume", "@DEFAULT_SINK@",
                  vol_buf,          NULL};
  spawn_pactl(argv);
  current_volume = value;
}

int volume_init(void) {
  volume_update();
  return 0;
}

int volume_get(void) { return current_volume; }
int volume_is_muted(void) { return is_muted; }

void volume_update(void) {
  if (!volume_proc.running) {
    char *argv[] = {"pactl", "get-sink-volume", "@DEFAULT_SINK@", NULL};
    if (proc_spawn(&volume_proc, argv, volume_query_done, NULL) != 0)
      fprintf(stderr, "zbar: failed to query the sink volume\n");
  }

  if (!mute_proc.running) {
    char *argv[] = {"pactl", "get-sink-mute", "@DEFAULT_SINK@", NULL};
    if (proc_spawn(&mute_proc, argv, mute_query_done, NULL) != 0)
      fprintf(stderr, "zbar: failed to query the sink mute state\n");
  }
}

int volume_fill_pollfds(struct pollfd *fds, int max) {
  int count = 0;
  if (count < max) {
    int fd = proc_poll_fd(&volume_proc);
    if (fd >= 0) {
      fds[count] = (struct pollfd){.fd = fd, .events = POLLIN, .revents = 0};
      count++;
    }
  }
  if (count < max) {
    int fd = proc_poll_fd(&mute_proc);
    if (fd >= 0) {
      fds[count] = (struct pollfd){.fd = fd, .events = POLLIN, .revents = 0};
      count++;
    }
  }
  return count;
}

void volume_poll(void) {
  proc_poll(&volume_proc);
  proc_poll(&mute_proc);
}

void volume_cleanup(void) {
  proc_cancel(&volume_proc);
  proc_cancel(&mute_proc);
}

int volume_get_width(void) { return 35; }

static bool slider_open = false;

int volume_click(int click_x, int start_x, int end_x) {
  if (click_x >= start_x && click_x <= end_x) {
    slider_open = !slider_open;
    return 1;
  }
  return 0;
}

bool volume_is_open(void) { return slider_open; }

void volume_close(void) { slider_open = false; }

void volume_draw_slider(ZbarRender *r, int x, int y, int width, int height) {
  render_rect(r, x, y, width, height, 0xFF1e1e2e);
  render_rect_outline(r, x, y, width, height, 0xFFFFFFFF, 1);

  int bar_x = x + 20;
  int bar_y = y + height / 2 - 5;
  int bar_w = width - 40;
  int bar_h = 10;
  render_rect(r, bar_x, bar_y, bar_w, bar_h, 0xFF444444);

  int fill_w = (current_volume * bar_w) / 100;
  render_rect(r, bar_x, bar_y, fill_w, bar_h, 0xFFFFFFFF);

  char buf[32];
  snprintf(buf, sizeof(buf), "%d%%", current_volume);
  render_text(r, bar_x + bar_w / 2 - 10, bar_y - 20, buf, 0xFFFFFFFF);
}

void volume_slider_click(int x, int y, int slider_x, int slider_width) {
  (void)y;
  int bar_w = slider_width - 40;
  int rx = x - slider_x;

  if (rx >= 20 && rx <= slider_width - 20) {
    float pct = (float)(rx - 20) / bar_w;
    if (pct < 0)
      pct = 0;
    if (pct > 1)
      pct = 1;
    pactl_set_volume((int)(pct * 100));
  }
}

void volume_draw(ZbarRender *r, int x, int y, int height) {
  int cx = x + 15;
  int cy = y + height / 2;

  render_rect(r, cx - 10, cy - 4, 4, 8, 0xFFFFFFFF);
  render_rect(r, cx - 6, cy - 6, 2, 12, 0xFFFFFFFF);

  int bars = (current_volume / 25);
  if (bars > 3)
    bars = 3;
  if (is_muted)
    bars = 0;

  for (int i = 0; i < 3; i++) {
    int h = 4 + (i * 4);
    uint32_t col = (i < bars) ? 0xFFFFFFFF : 0xFF444444;

    int bx = cx + (i * 4);
    int by = cy - (h / 2);

    render_rect(r, bx, by, 2, h, col);
  }

  if (is_muted) {
    render_rect(r, cx + 5, cy - 2, 4, 4, 0xFFFF0000);
  }
}

void volume_toggle_mute(void) {
  char *argv[] = {"pactl", "set-sink-mute", "@DEFAULT_SINK@", "toggle", NULL};
  spawn_pactl(argv);
  is_muted = !is_muted;
}

void volume_set(int value) {
  if (value < 0)
    value = 0;
  if (value > 150)
    value = 150;
  pactl_set_volume(value);
}

void volume_scroll(int delta) {
  int step = 5; // 5% per scroll
  int new_vol = current_volume + (delta > 0 ? step : -step);
  if (new_vol < 0)
    new_vol = 0;
  if (new_vol > 150)
    new_vol = 150;

  pactl_set_volume(new_vol);
}
