#define _POSIX_C_SOURCE 200809L
#include "bar.h"
#include "render.h"
#include "widgets/battery.h"
#include "widgets/clock.h"
#include "widgets/integrations.h"
#include "widgets/network.h"
#include "widgets/volume.h"
#include "widgets/window_title.h"
#include "widgets/workspaces.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

// Popup content dimensions (drawn below the bar area)
#define CALENDAR_WIDTH 260
#define CALENDAR_HEIGHT 200
#define VOLUME_POPUP_WIDTH 260
#define VOLUME_POPUP_HEIGHT 40

struct ZbarBar {
  ZbarConfig *config;
  struct wl_display *display;
  struct wl_registry *registry;
  struct wl_compositor *compositor;
  struct wl_shm *shm;
  struct zwlr_layer_shell_v1 *layer_shell;
  struct wl_seat *seat;
  struct wl_output *output;

  struct wl_surface *surface;
  struct zwlr_layer_surface_v1 *layer_surface;
  struct wl_buffer *buffer;

  ZbarRender *renderer;
  void *shm_data;
  size_t shm_size;

  int width;
  int height;
  bool running;

  struct wl_pointer *pointer;
  int pointer_x, pointer_y;
};

// --- SHM Helper ---
static int create_shm_file(size_t size) {
  char name[] = "/zbar-shm-XXXXXX";
  const char *runtime_dir = getenv("XDG_RUNTIME_DIR");
  if (!runtime_dir)
    return -1;

  char path[256];
  snprintf(path, sizeof(path), "%s%s", runtime_dir, name);

  int fd = mkstemp(path);
  if (fd < 0)
    return -1;

  unlink(path);

  if (ftruncate(fd, size) < 0) {
    close(fd);
    return -1;
  }

  return fd;
}

static void resize_buffer(ZbarBar *bar, int width, int height) {
  if (bar->renderer) {
    render_destroy(bar->renderer);
    bar->renderer = NULL;
  }

  if (bar->buffer) {
    wl_buffer_destroy(bar->buffer);
    bar->buffer = NULL;
  }

  if (bar->shm_data && bar->shm_size > 0) {
    munmap(bar->shm_data, bar->shm_size);
  }

  // Pixman uses 32-bit (4 bytes) per pixel usually for ARGB
  int stride = width * 4;
  size_t size = stride * height;

  int fd = create_shm_file(size);
  if (fd < 0) {
    fprintf(stderr, "Failed to create SHM file\n");
    return;
  }

  bar->shm_data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  bar->shm_size = size;

  struct wl_shm_pool *pool = wl_shm_create_pool(bar->shm, fd, size);
  bar->buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride,
                                          WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  close(fd);

  // Create renderer wrapper
  bar->renderer =
      render_create((uint32_t *)bar->shm_data, width, height, stride);
}

// --- Layer Shell Events ---
static void layer_surface_configure(void *data,
                                    struct zwlr_layer_surface_v1 *layer_surface,
                                    uint32_t serial, uint32_t width,
                                    uint32_t height) {
  ZbarBar *bar = data;
  bar->width = width;
  bar->height = height;

  resize_buffer(bar, width, height);
  zwlr_layer_surface_v1_ack_configure(layer_surface, serial);
  bar_redraw(bar);
}

static void layer_surface_closed(void *data,
                                 struct zwlr_layer_surface_v1 *layer_surface) {
  ZbarBar *bar = data;
  bar->running = false;
}

static const struct zwlr_layer_surface_v1_listener layer_surface_listener = {
    .configure = layer_surface_configure,
    .closed = layer_surface_closed,
};

// --- Pointer Events ---
static void pointer_enter(void *data, struct wl_pointer *pointer,
                          uint32_t serial, struct wl_surface *surface,
                          wl_fixed_t surface_x, wl_fixed_t surface_y) {
  ZbarBar *bar = data;
  bar->pointer_x = wl_fixed_to_int(surface_x);
  bar->pointer_y = wl_fixed_to_int(surface_y);
}

static void pointer_leave(void *data, struct wl_pointer *pointer,
                          uint32_t serial, struct wl_surface *surface) {
  ZbarBar *bar = data;
  bar->pointer_x = -1;
  bar->pointer_y = -1;
}

static void pointer_motion(void *data, struct wl_pointer *pointer,
                           uint32_t time, wl_fixed_t surface_x,
                           wl_fixed_t surface_y) {
  ZbarBar *bar = data;
  bar->pointer_x = wl_fixed_to_int(surface_x);
  bar->pointer_y = wl_fixed_to_int(surface_y);
}

static void pointer_button(void *data, struct wl_pointer *pointer,
                           uint32_t serial, uint32_t time, uint32_t button,
                           uint32_t state) {
  ZbarBar *bar = data;
  // Widget layout helpers dereference the renderer, so bail out when no
  // buffer has been created yet (or after a failed resize).
  if (!bar->renderer)
    return;

  int bar_h = bar->config->appearance.height;

  if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
    if (button == BTN_LEFT) {
      if (bar->pointer_y < bar_h) {
        // --- Bar Area Clicks ---
        // Workspaces (Left)
        int ws_x = 20;
        int ws_w = workspaces_get_width();
        if (bar->pointer_x >= ws_x && bar->pointer_x <= ws_x + ws_w) {
          workspaces_click(bar->pointer_x, ws_x, ws_x + ws_w);
        }

        // Integrations (Center)
        int center_x = bar->width / 2;
        int integ_w = 400; // Fixed width from bar_redraw
        int integ_x = center_x - 200;
        if (bar->pointer_x >= integ_x && bar->pointer_x <= integ_x + integ_w) {
          integrations_click(bar->pointer_x, integ_w);
        }

        // Right Widgets
        int x_right = bar->width - 20;

        // Clock
        int clock_w = clock_get_width(bar->renderer);
        int clock_x = x_right - clock_w;
        if (bar->pointer_x >= clock_x && bar->pointer_x <= x_right) {
          clock_click(bar->pointer_x, clock_x, x_right);
        }
        x_right -= clock_w + 20;

        // Battery
        int bat_w = battery_get_width();
        x_right -= bat_w + 15;

        // Network
        int net_w = network_get_width();
        x_right -= net_w + 15;

        // Volume
        int vol_w = volume_get_width();
        int vol_x = x_right - vol_w;
        if (bar->pointer_x >= vol_x && bar->pointer_x <= x_right) {
          volume_click(bar->pointer_x, vol_x, x_right);
        }
      } else {
        // --- Popup Area Clicks ---
        if (volume_is_open()) {
          // Calc slider position (must match redraw)
          int x_right = bar->width - 20 - clock_get_width(bar->renderer) - 20 -
                        battery_get_width() - 15 - network_get_width() - 15;
          int vol_w_local = volume_get_width();
          x_right -= vol_w_local;
          int vol_x_start = x_right;

          int slider_w = 200;
          int slider_x = vol_x_start + vol_w_local - slider_w + 30;
          if (slider_x > bar->width - slider_w)
            slider_x = bar->width - slider_w;

          volume_slider_click(bar->pointer_x, bar->pointer_y, slider_x,
                              slider_w);
        }
      }

      // --- Resize Logic Check ---
      int target_h = bar_h;
      if (clock_is_open())
        target_h = bar_h + CALENDAR_HEIGHT;
      else if (volume_is_open())
        target_h = bar_h + VOLUME_POPUP_HEIGHT;

      if (bar->height != target_h) {
        zwlr_layer_surface_v1_set_size(bar->layer_surface, bar->width,
                                       target_h);
        zwlr_layer_surface_v1_set_exclusive_zone(
            bar->layer_surface, bar_h + bar->config->appearance.gaps_out);
        wl_surface_commit(bar->surface);
      } else {
        bar_redraw(bar);
      }
    } else if (button == BTN_RIGHT) {
      if (bar->pointer_y < bar_h) {
        int center_x = bar->width / 2;
        int integ_w = 400;
        int integ_x = center_x - 200;
        if (bar->pointer_x >= integ_x && bar->pointer_x <= integ_x + integ_w) {
          integrations_right_click();
          // Script handles its own UI via external process (zmenu)
          // No need to resize bar
        }
      }
    }
  }
}

static void pointer_axis(void *data, struct wl_pointer *pointer, uint32_t time,
                         uint32_t axis, wl_fixed_t value) {
  (void)pointer;
  (void)time;

  ZbarBar *bar = data;

  // Only handle vertical scroll (axis 0)
  if (axis != 0)
    return;

  if (!bar->renderer)
    return;

  if (bar->pointer_y >= 0 &&
      bar->pointer_y < bar->config->appearance.height) {
    // Calculate volume widget position (same logic as bar_redraw)
    int x_right = bar->width - 20;
    int clock_w = clock_get_width(bar->renderer);
    x_right -= clock_w + 20;
    x_right -= battery_get_width() + 15;
    x_right -= network_get_width() + 15;
    int vol_w = volume_get_width();
    int vol_x = x_right - vol_w;

    // Check if pointer is over volume widget
    if (bar->pointer_x >= vol_x && bar->pointer_x <= x_right) {
      int delta = wl_fixed_to_int(value);
      // Wayland: negative value = scroll up, positive = scroll down
      volume_scroll(delta < 0 ? 1 : -1);
      bar_redraw(bar);
    }
  }
}

static const struct wl_pointer_listener pointer_listener = {
    .enter = pointer_enter,
    .leave = pointer_leave,
    .motion = pointer_motion,
    .button = pointer_button,
    .axis = pointer_axis,
};

// --- Seat & Registry (omitted boilerplate same as before, simplified for
// prompt) ... Wait, I must provide full file or it breaks. Copied previous
// logic.

static void seat_capabilities(void *data, struct wl_seat *seat,
                              uint32_t capabilities) {
  ZbarBar *bar = data;
  if (capabilities & WL_SEAT_CAPABILITY_POINTER) {
    bar->pointer = wl_seat_get_pointer(seat);
    wl_pointer_add_listener(bar->pointer, &pointer_listener, bar);
  }
}
static void seat_name(void *data, struct wl_seat *seat, const char *name) {}
static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_capabilities, .name = seat_name};

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *interface,
                            uint32_t version) {
  ZbarBar *bar = data;
  if (strcmp(interface, wl_compositor_interface.name) == 0) {
    bar->compositor =
        wl_registry_bind(registry, name, &wl_compositor_interface, 4);
  } else if (strcmp(interface, wl_shm_interface.name) == 0) {
    bar->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
  } else if (strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0) {
    bar->layer_shell =
        wl_registry_bind(registry, name, &zwlr_layer_shell_v1_interface, 1);
  } else if (strcmp(interface, wl_seat_interface.name) == 0) {
    bar->seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
    wl_seat_add_listener(bar->seat, &seat_listener, bar);
  } else if (strcmp(interface, wl_output_interface.name) == 0) {
    if (!bar->output) {
      bar->output = wl_registry_bind(registry, name, &wl_output_interface, 1);
    }
  }
}
static void registry_global_remove(void *data, struct wl_registry *registry,
                                   uint32_t name) {}
static const struct wl_registry_listener registry_listener = {
    .global = registry_global, .global_remove = registry_global_remove};

// --- Public API ---

ZbarBar *bar_create(ZbarConfig *config) {
  ZbarBar *bar = calloc(1, sizeof(ZbarBar));
  bar->config = config;
  bar->running = true;

  bar->display = wl_display_connect(NULL);
  if (!bar->display) {
    fprintf(stderr, "Failed to connect to Wayland display\n");
    free(bar);
    return NULL;
  }

  bar->registry = wl_display_get_registry(bar->display);
  wl_registry_add_listener(bar->registry, &registry_listener, bar);
  wl_display_roundtrip(bar->display);

  if (!bar->compositor || !bar->shm || !bar->layer_shell) {
    return NULL;
  }

  bar->surface = wl_compositor_create_surface(bar->compositor);
  bar->layer_surface = zwlr_layer_shell_v1_get_layer_surface(
      bar->layer_shell, bar->surface, bar->output,
      ZWLR_LAYER_SHELL_V1_LAYER_TOP, "zbar");

  zwlr_layer_surface_v1_add_listener(bar->layer_surface,
                                     &layer_surface_listener, bar);
  zwlr_layer_surface_v1_set_anchor(bar->layer_surface,
                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(bar->layer_surface, 0,
                                 config->appearance.height);
  zwlr_layer_surface_v1_set_exclusive_zone(bar->layer_surface,
                                           config->appearance.height +
                                               config->appearance.gaps_out);
  zwlr_layer_surface_v1_set_margin(
      bar->layer_surface, config->appearance.gaps_out,
      config->appearance.gaps_out, 0, config->appearance.gaps_out);

  wl_surface_commit(bar->surface);
  wl_display_roundtrip(bar->display);

  return bar;
}

void bar_destroy(ZbarBar *bar) {
  if (!bar)
    return;
  if (bar->renderer)
    render_destroy(bar->renderer);
  // ... destroy wl objects
  if (bar->pointer)
    wl_pointer_destroy(bar->pointer);
  if (bar->seat)
    wl_seat_destroy(bar->seat);
  if (bar->layer_surface)
    zwlr_layer_surface_v1_destroy(bar->layer_surface);
  if (bar->surface)
    wl_surface_destroy(bar->surface);
  if (bar->output)
    wl_output_destroy(bar->output);
  if (bar->layer_shell)
    zwlr_layer_shell_v1_destroy(bar->layer_shell);
  if (bar->shm)
    wl_shm_destroy(bar->shm);
  if (bar->compositor)
    wl_compositor_destroy(bar->compositor);
  if (bar->registry)
    wl_registry_destroy(bar->registry);
  if (bar->display)
    wl_display_disconnect(bar->display);
  free(bar);
}

void bar_redraw(ZbarBar *bar) {
  if (!bar->renderer)
    return;

  int bar_h = bar->config->appearance.height;

  render_clear(bar->renderer, 0x00000000);

  // Bar background: RGB from the config, alpha from background_opacity.
  uint32_t bg_rgb = bar->config->appearance.background_color & 0x00FFFFFF;
  uint32_t bg_alpha =
      (uint32_t)(bar->config->appearance.background_opacity * 255 / 100);
  render_rect(bar->renderer, 0, 0, bar->width, bar_h,
              (bg_alpha << 24) | bg_rgb);

  int popup_x = -1, popup_w = -1;
  int x_right_ref = bar->width - 20;

  int clock_w_ref = clock_get_width(bar->renderer);
  int clock_x_ref = x_right_ref - clock_w_ref;
  x_right_ref -= clock_w_ref + 20;
  x_right_ref -= battery_get_width() + 15;
  x_right_ref -= network_get_width() + 15;
  int vol_w_ref = volume_get_width();
  int vol_x_ref = x_right_ref - vol_w_ref;

  if (bar->height != bar_h && bar->height > bar_h) {
    if (clock_is_open()) {
      int cal_w = CALENDAR_WIDTH;
      int cal_h = CALENDAR_HEIGHT;
      int cal_x = clock_x_ref + clock_w_ref - cal_w;
      if (cal_x < 0)
        cal_x = 0;

      popup_x = cal_x;
      popup_w = cal_w;

      clock_draw_calendar(bar->renderer, cal_x, bar_h, cal_w, cal_h);
    } else if (volume_is_open()) {
      int slider_w = VOLUME_POPUP_WIDTH;
      int slider_h = VOLUME_POPUP_HEIGHT;
      int slider_x = vol_x_ref + vol_w_ref - slider_w + 30;
      if (slider_x > bar->width - slider_w)
        slider_x = bar->width - slider_w;

      popup_x = slider_x;
      popup_w = slider_w;

      volume_draw_slider(bar->renderer, slider_x, bar_h, slider_w, slider_h);
    }
  }

  if (bar->config->appearance.border_width > 0) {
    uint32_t b_col = bar->config->appearance.border_color;
    int b_w = bar->config->appearance.border_width;

    render_rect(bar->renderer, 0, 0, bar->width, b_w, b_col);
    render_rect(bar->renderer, 0, 0, b_w, bar_h, b_col);
    render_rect(bar->renderer, bar->width - b_w, 0, b_w, bar_h, b_col);

    if (popup_x != -1) {
      if (popup_x > 0)
        render_rect(bar->renderer, 0, bar_h - b_w, popup_x, b_w, b_col);
      int right_seg_start = popup_x + popup_w;
      if (right_seg_start < bar->width)
        render_rect(bar->renderer, right_seg_start, bar_h - b_w,
                    bar->width - right_seg_start, b_w, b_col);

      render_rect(bar->renderer, popup_x, bar_h, b_w, bar->height - bar_h,
                  b_col);
      render_rect(bar->renderer, popup_x + popup_w - b_w, bar_h, b_w,
                  bar->height - bar_h, b_col);
      render_rect(bar->renderer, popup_x, bar->height - b_w, popup_w, b_w,
                  b_col);

    } else {
      render_rect(bar->renderer, 0, bar_h - b_w, bar->width, b_w, b_col);
    }
  }

  render_set_font(bar->renderer, bar->config->appearance.font);

  workspaces_draw(bar->renderer, 20, 0, bar_h);

  window_title_draw(bar->renderer, 300, 0, bar->width / 2 - 300 - 200, bar_h);

  integrations_draw(bar->renderer, bar->width / 2 - 200, 0, 400, bar_h);

  int x_right = bar->width - 20;
  int clock_w = clock_get_width(bar->renderer);
  x_right -= clock_w;
  clock_draw(bar->renderer, x_right, 0, bar_h);
  x_right -= 20;

  x_right -= battery_get_width();
  battery_draw(bar->renderer, x_right, 0, bar_h);
  x_right -= 15;

  x_right -= network_get_width();
  network_draw(bar->renderer, x_right, 0, bar_h);
  x_right -= 15;

  int vol_w = volume_get_width();
  x_right -= vol_w;
  volume_draw(bar->renderer, x_right, 0, bar_h);

  wl_surface_attach(bar->surface, bar->buffer, 0, 0);
  wl_surface_damage(bar->surface, 0, 0, bar->width, bar->height);
  wl_surface_commit(bar->surface);
}

int bar_run(ZbarBar *bar) {
  struct pollfd fds[1];
  while (bar->running && wl_display_get_error(bar->display) == 0) {
    while (wl_display_prepare_read(bar->display) != 0)
      wl_display_dispatch_pending(bar->display);
    wl_display_flush(bar->display);
    fds[0].fd = wl_display_get_fd(bar->display);
    fds[0].events = POLLIN;
    fds[0].revents = 0;
    int ret = poll(fds, 1, 100);
    if (ret > 0)
      wl_display_read_events(bar->display);
    else
      wl_display_cancel_read(bar->display);
    if (wl_display_dispatch_pending(bar->display) < 0)
      break;

    static struct timespec last = {0, 0};
    static bool volume_initialized = false;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    long diff_ms = (now.tv_sec - last.tv_sec) * 1000 +
                   (now.tv_nsec - last.tv_nsec) / 1000000;

    if (diff_ms >= 100) { // Update every 100ms
      if (!volume_initialized) {
        // volume_update is not part of the periodic cycle (pactl spawn on
        // every tick is wasteful); run it once on the first tick, which
        // replaces the old blocking volume_init().
        volume_update();
        volume_initialized = true;
      }
      workspaces_update();
      window_title_update();
      clock_update();
      network_update();
      battery_update();
      integrations_update();
      bar_redraw(bar);
      last = now;
    }
  }
  return 0;
}

// Getters
struct wl_display *bar_get_display(ZbarBar *bar) { return bar->display; }
int bar_get_width(ZbarBar *bar) { return bar->width; }
int bar_get_height(ZbarBar *bar) { return bar->height; }
