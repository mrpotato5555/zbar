#define _POSIX_C_SOURCE 200809L
#include "bar.h"
#include "control.h"
#include "json_util.h"
#include "render.h"
#include "tooltip.h"
#include "widgets/battery.h"
#include "widgets/clock.h"
#include "widgets/integrations.h"
#include "widgets/network.h"
#include "widgets/volume.h"
#include "widgets/window_title.h"
#include "widgets/workspaces.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#include <errno.h>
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
  struct wl_region *input_region;

  ZbarRender *renderer;
  void *shm_data;
  size_t shm_size;

  int width;
  int height;
  bool running;
  bool visible;

  /* Transient IPC notify overlay (agent -> human messages). */
  char *notify_text;
  struct timespec notify_until;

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
    bar->shm_data = NULL;
    bar->shm_size = 0;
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
  if (bar->shm_data == MAP_FAILED) {
    bar->shm_data = NULL;
    close(fd);
    fprintf(stderr, "Failed to map SHM buffer\n");
    return;
  }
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

// --- Layout ---
//
// One source of truth for widget and popup geometry. Drawing, click
// handling and scroll handling all consume this, so they cannot drift
// apart.

#define SLIDER_INSET 30

typedef struct {
  int bar_h;
  int workspaces_x;
  int title_x, title_w;
  int integrations_x, integrations_w;
  int clock_x, clock_w;
  int battery_x, battery_w;
  int network_x, network_w;
  int volume_x, volume_w;
  int popup_x, popup_w; // -1 when no popup is open
} BarLayout;

static bool rect_contains(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x <= rx + rw && y >= ry && y <= ry + rh;
}

static BarLayout bar_compute_layout(ZbarBar *bar) {
  BarLayout l = {0};
  l.bar_h = bar->config->appearance.height;

  const ZbarLayout *lo = &bar->config->layout;
  l.workspaces_x = lo->margin;

  l.integrations_w = lo->integrations_width;
  l.integrations_x = bar->width / 2 - lo->integrations_width / 2;

  l.title_x = lo->title_x;
  l.title_w = bar->width / 2 - lo->title_x - lo->integrations_width / 2;
  if (l.title_w < 0)
    l.title_w = 0;

  int x_right = bar->width - lo->margin;

  l.clock_w = clock_get_width(bar->renderer);
  x_right -= l.clock_w;
  l.clock_x = x_right;
  x_right -= lo->margin;

  l.battery_w = battery_get_width();
  x_right -= l.battery_w;
  l.battery_x = x_right;
  x_right -= lo->widget_gap;

  l.network_w = network_get_width();
  x_right -= l.network_w;
  l.network_x = x_right;
  x_right -= lo->widget_gap;

  l.volume_w = volume_get_width();
  x_right -= l.volume_w;
  l.volume_x = x_right;

  l.popup_x = -1;
  l.popup_w = 0;
  if (bar->height > l.bar_h) {
    if (clock_is_open()) {
      l.popup_w = CALENDAR_WIDTH;
      l.popup_x = l.clock_x + l.clock_w - CALENDAR_WIDTH;
      if (l.popup_x < 0)
        l.popup_x = 0;
    } else if (volume_is_open()) {
      l.popup_w = VOLUME_POPUP_WIDTH;
      l.popup_x = l.volume_x + l.volume_w - VOLUME_POPUP_WIDTH + SLIDER_INSET;
      if (l.popup_x > bar->width - VOLUME_POPUP_WIDTH)
        l.popup_x = bar->width - VOLUME_POPUP_WIDTH;
    }
  }

  return l;
}

// Input region: the bar strip plus, when a popup is open, the popup
// rectangle. The transparent area below an open popup stays
// click-through, so it no longer swallows clicks meant for windows
// underneath.
static void bar_update_input_region(ZbarBar *bar) {
  if (!bar->surface || !bar->compositor || !bar->renderer)
    return;

  if (bar->input_region)
    wl_region_destroy(bar->input_region);
  bar->input_region = wl_compositor_create_region(bar->compositor);
  if (!bar->input_region)
    return;

  BarLayout layout = bar_compute_layout(bar);
  wl_region_add(bar->input_region, 0, 0, bar->width, layout.bar_h);
  if (layout.popup_x != -1)
    wl_region_add(bar->input_region, layout.popup_x, layout.bar_h,
                  layout.popup_w, bar->height - layout.bar_h);

  wl_surface_set_input_region(bar->surface, bar->input_region);
}

// Height the layer surface needs for the current state: bar strip plus
// popup content or tooltip box.
static int bar_desired_height(ZbarBar *bar) {
  int bar_h = bar->config->appearance.height;
  if (clock_is_open())
    return bar_h + CALENDAR_HEIGHT;
  if (volume_is_open())
    return bar_h + VOLUME_POPUP_HEIGHT;
  return bar_h + tooltip_required_height();
}

// Reserve screen space for the bar. The protocol says "the exclusive zone
// includes the margin" and wlroots adds the surface's top margin to it
// (usable_area.y += exclusive_zone + margin.top), so only the bar height
// is reserved here. The configured gaps_out is the space above/around the
// bar; the gap below the bar is the compositor's own window gap.
static void bar_apply_exclusive_zone(ZbarBar *bar) {
  zwlr_layer_surface_v1_set_exclusive_zone(bar->layer_surface,
                                           bar->config->appearance.height);
}

// Pick the tooltip for the widget under the pointer (if any) and feed
// the hover state machine. Suppressed while a popup is open.
static void bar_update_tooltips(ZbarBar *bar) {
  if (!bar->renderer || bar->pointer_x < 0 || bar->pointer_y < 0 ||
      clock_is_open() || volume_is_open()) {
    tooltip_clear();
    return;
  }

  BarLayout layout = bar_compute_layout(bar);
  int x = bar->pointer_x;
  int y = bar->pointer_y;

  if (y >= layout.bar_h) {
    tooltip_clear();
    return;
  }

  char text[TOOLTIP_MAX_LEN] = "";
  int rx = 0, rw = 0;

  if (rect_contains(x, y, layout.title_x, 0, layout.title_w, layout.bar_h)) {
    const char *title = window_title_get();
    if (title && title[0]) {
      snprintf(text, sizeof(text), "%s", title);
      rx = layout.title_x;
      rw = layout.title_w;
    }
  } else if (rect_contains(x, y, layout.clock_x, 0, layout.clock_w,
                           layout.bar_h)) {
    snprintf(text, sizeof(text), "%s -- %s", clock_get_time(),
             clock_get_date());
    rx = layout.clock_x;
    rw = layout.clock_w;
  } else if (rect_contains(x, y, layout.battery_x, 0, layout.battery_w,
                           layout.bar_h)) {
    const char *state = "unknown";
    switch (battery_get_state()) {
    case BATTERY_CHARGING:
      state = "charging";
      break;
    case BATTERY_DISCHARGING:
      state = "discharging";
      break;
    case BATTERY_FULL:
      state = "full";
      break;
    }
    snprintf(text, sizeof(text), "Battery: %d%% (%s)", battery_get_percent(),
             state);
    rx = layout.battery_x;
    rw = layout.battery_w;
  } else if (rect_contains(x, y, layout.network_x, 0, layout.network_w,
                           layout.bar_h)) {
    const char *state = "disconnected";
    switch (network_get_status()) {
    case NETWORK_ETHERNET:
      state = "ethernet";
      break;
    case NETWORK_WIFI_EXCELLENT:
      state = "wi-fi excellent";
      break;
    case NETWORK_WIFI_GOOD:
      state = "wi-fi good";
      break;
    case NETWORK_WIFI_OK:
    case NETWORK_WIFI_WEAK:
      state = "wi-fi weak";
      break;
    default:
      break;
    }
    snprintf(text, sizeof(text), "%s: %s", network_get_interface(), state);
    rx = layout.network_x;
    rw = layout.network_w;
  } else if (rect_contains(x, y, layout.volume_x, 0, layout.volume_w,
                           layout.bar_h)) {
    if (volume_is_muted())
      snprintf(text, sizeof(text), "Volume: %d%% (muted)", volume_get());
    else
      snprintf(text, sizeof(text), "Volume: %d%%", volume_get());
    rx = layout.volume_x;
    rw = layout.volume_w;
  } else if (rect_contains(x, y, layout.workspaces_x, 0,
                           workspaces_get_width(), layout.bar_h)) {
    snprintf(text, sizeof(text), "Workspaces");
    rx = layout.workspaces_x;
    rw = workspaces_get_width();
  }

  if (text[0] == '\0')
    tooltip_clear();
  else
    tooltip_set(text, rx, 0, rw, layout.bar_h);
}

// --- Change tracking ---
//
// Snapshot of everything that is drawn; comparing against it each tick
// lets the bar mark only the widget rects that changed instead of
// repainting at a fixed cadence.

typedef struct {
  char clock_time[64];
  char clock_date[64];
  char title[256];
  char integrations[1024];
  int volume;
  int volume_muted;
  int battery_percent;
  int battery_state;
  int network_status;
  char network_iface[32];
  uint32_t workspaces_version;
  char tooltip[TOOLTIP_MAX_LEN];
  bool initialized;
} BarSnapshot;

static BarSnapshot bar_snapshot;

static void bar_snapshot_store(void) {
  snprintf(bar_snapshot.clock_time, sizeof(bar_snapshot.clock_time), "%s",
           clock_get_time());
  snprintf(bar_snapshot.clock_date, sizeof(bar_snapshot.clock_date), "%s",
           clock_get_date());
  snprintf(bar_snapshot.title, sizeof(bar_snapshot.title), "%s",
           window_title_get());
  snprintf(bar_snapshot.integrations, sizeof(bar_snapshot.integrations), "%s",
           integrations_get_text());
  bar_snapshot.volume = volume_get();
  bar_snapshot.volume_muted = volume_is_muted();
  bar_snapshot.battery_percent = battery_get_percent();
  bar_snapshot.battery_state = (int)battery_get_state();
  bar_snapshot.network_status = (int)network_get_status();
  snprintf(bar_snapshot.network_iface, sizeof(bar_snapshot.network_iface),
           "%s", network_get_interface());
  bar_snapshot.workspaces_version = workspaces_get_version();
  snprintf(bar_snapshot.tooltip, sizeof(bar_snapshot.tooltip), "%s",
           tooltip_get_text());
}

static void bar_mark_changes(ZbarBar *bar) {
  if (!bar->renderer)
    return;

  BarLayout layout = bar_compute_layout(bar);

  if (!bar_snapshot.initialized) {
    render_mark_full_redraw(bar->renderer);
    bar_snapshot_store();
    bar_snapshot.initialized = true;
    return;
  }

  if (strcmp(clock_get_time(), bar_snapshot.clock_time) != 0 ||
      strcmp(clock_get_date(), bar_snapshot.clock_date) != 0) {
    render_mark_dirty(bar->renderer, layout.clock_x, 0, layout.clock_w,
                      layout.bar_h);
  }

  if (layout.title_w > 0 &&
      strcmp(window_title_get(), bar_snapshot.title) != 0) {
    render_mark_dirty(bar->renderer, layout.title_x, 0, layout.title_w,
                      layout.bar_h);
  }

  if (strcmp(integrations_get_text(), bar_snapshot.integrations) != 0) {
    render_mark_dirty(bar->renderer, layout.integrations_x, 0,
                      layout.integrations_w, layout.bar_h);
  }

  if (volume_get() != bar_snapshot.volume ||
      volume_is_muted() != bar_snapshot.volume_muted) {
    render_mark_dirty(bar->renderer, layout.volume_x, 0, layout.volume_w,
                      layout.bar_h);
    if (volume_is_open() && layout.popup_x != -1)
      render_mark_dirty(bar->renderer, layout.popup_x, layout.bar_h,
                        layout.popup_w, bar->height - layout.bar_h);
  }

  if (battery_get_percent() != bar_snapshot.battery_percent ||
      (int)battery_get_state() != bar_snapshot.battery_state) {
    render_mark_dirty(bar->renderer, layout.battery_x, 0, layout.battery_w,
                      layout.bar_h);
  }

  if ((int)network_get_status() != bar_snapshot.network_status ||
      strcmp(network_get_interface(), bar_snapshot.network_iface) != 0) {
    render_mark_dirty(bar->renderer, layout.network_x, 0, layout.network_w,
                      layout.bar_h);
  }

  if (workspaces_get_version() != bar_snapshot.workspaces_version) {
    render_mark_dirty(bar->renderer, layout.workspaces_x, 0,
                      workspaces_get_width(), layout.bar_h);
  }

  if (bar->height > layout.bar_h &&
      strcmp(tooltip_get_text(), bar_snapshot.tooltip) != 0) {
    render_mark_dirty(bar->renderer, 0, layout.bar_h, bar->width,
                      bar->height - layout.bar_h);
  }

  bar_snapshot_store();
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
  bar_update_input_region(bar);
  zwlr_layer_surface_v1_ack_configure(layer_surface, serial);
  bar_redraw(bar);
}

static void layer_surface_closed(void *data,
                                 struct zwlr_layer_surface_v1 *layer_surface) {
  (void)layer_surface;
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
  (void)pointer;
  (void)serial;
  (void)surface;
  ZbarBar *bar = data;
  bar->pointer_x = wl_fixed_to_int(surface_x);
  bar->pointer_y = wl_fixed_to_int(surface_y);
}

static void pointer_leave(void *data, struct wl_pointer *pointer,
                          uint32_t serial, struct wl_surface *surface) {
  (void)pointer;
  (void)serial;
  (void)surface;
  ZbarBar *bar = data;
  bar->pointer_x = -1;
  bar->pointer_y = -1;
}

static void pointer_motion(void *data, struct wl_pointer *pointer,
                           uint32_t time, wl_fixed_t surface_x,
                           wl_fixed_t surface_y) {
  (void)pointer;
  (void)time;
  ZbarBar *bar = data;
  bar->pointer_x = wl_fixed_to_int(surface_x);
  bar->pointer_y = wl_fixed_to_int(surface_y);
}

static void pointer_button(void *data, struct wl_pointer *pointer,
                           uint32_t serial, uint32_t time, uint32_t button,
                           uint32_t state) {
  (void)pointer;
  (void)serial;
  (void)time;
  ZbarBar *bar = data;
  // Widget layout helpers dereference the renderer, so bail out when no
  // buffer has been created yet (or after a failed resize).
  if (!bar->renderer)
    return;

  BarLayout layout = bar_compute_layout(bar);
  int bar_h = layout.bar_h;

  if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
    tooltip_clear();

    if (button == BTN_LEFT) {
      int px = bar->pointer_x;
      int py = bar->pointer_y;
      bool in_bar = py >= 0 && py < bar_h;
      bool over_clock =
          rect_contains(px, py, layout.clock_x, 0, layout.clock_w, bar_h);
      bool over_volume =
          rect_contains(px, py, layout.volume_x, 0, layout.volume_w, bar_h);
      bool in_popup = !in_bar && layout.popup_x != -1 &&
                      rect_contains(px, py, layout.popup_x, bar_h,
                                    layout.popup_w, bar->height - bar_h);

      if (in_bar) {
        // --- Bar Area Clicks ---

        if (rect_contains(px, py, layout.workspaces_x, 0,
                          workspaces_get_width(), bar_h)) {
          workspaces_click(px, layout.workspaces_x,
                           layout.workspaces_x + workspaces_get_width());
        }

        if (rect_contains(px, py, layout.integrations_x, 0,
                          layout.integrations_w, bar_h)) {
          integrations_click(px, layout.integrations_w);
        }

        if (rect_contains(px, py, layout.clock_x, 0, layout.clock_w, bar_h)) {
          clock_click(px, layout.clock_x, layout.clock_x + layout.clock_w);
        }

        if (rect_contains(px, py, layout.volume_x, 0, layout.volume_w,
                          bar_h)) {
          volume_click(px, layout.volume_x,
                       layout.volume_x + layout.volume_w);
        }
      } else if (volume_is_open() && in_popup) {
        // --- Popup Area Clicks ---
        volume_slider_click(px, py, layout.popup_x, layout.popup_w);
      }

      // Clicking outside closes the open popup; only one popup can be
      // open at a time.
      if (clock_is_open() && !over_clock && !in_popup)
        clock_close();
      if (volume_is_open() && !over_volume && !in_popup)
        volume_close();
      if (clock_is_open() && volume_is_open())
        volume_close();

      // Popup state may have changed; keep the input region in sync.
      bar_update_input_region(bar);

      // --- Resize Logic Check ---
      int target_h = bar_desired_height(bar);

      if (bar->height != target_h) {
        zwlr_layer_surface_v1_set_size(bar->layer_surface, bar->width,
                                       target_h);
        bar_apply_exclusive_zone(bar);
        wl_surface_commit(bar->surface);
      } else {
        render_mark_full_redraw(bar->renderer);
        bar_redraw(bar);
      }
    } else if (button == BTN_RIGHT) {
      if (rect_contains(bar->pointer_x, bar->pointer_y, layout.integrations_x,
                        0, layout.integrations_w, bar_h)) {
        integrations_right_click();
        // Script handles its own UI via external process (zmenu)
        // No need to resize bar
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

  BarLayout layout = bar_compute_layout(bar);

  // Check if pointer is over volume widget
  if (bar->pointer_y >= 0 && bar->pointer_y < layout.bar_h &&
      rect_contains(bar->pointer_x, bar->pointer_y, layout.volume_x, 0,
                    layout.volume_w, layout.bar_h)) {
    int delta = wl_fixed_to_int(value);
    // Wayland: negative value = scroll up, positive = scroll down
    volume_scroll(delta < 0 ? 1 : -1);
    render_mark_full_redraw(bar->renderer);
    bar_redraw(bar);
  }
}

static const struct wl_pointer_listener pointer_listener = {
    .enter = pointer_enter,
    .leave = pointer_leave,
    .motion = pointer_motion,
    .button = pointer_button,
    .axis = pointer_axis,
};

// --- Seat & Registry ---

static void seat_capabilities(void *data, struct wl_seat *seat,
                              uint32_t capabilities) {
  ZbarBar *bar = data;
  if (capabilities & WL_SEAT_CAPABILITY_POINTER) {
    bar->pointer = wl_seat_get_pointer(seat);
    wl_pointer_add_listener(bar->pointer, &pointer_listener, bar);
  }
}
static void seat_name(void *data, struct wl_seat *seat, const char *name) {
  (void)data;
  (void)seat;
  (void)name;
}
static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_capabilities, .name = seat_name};

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *interface,
                            uint32_t version) {
  (void)version;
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
                                   uint32_t name) {
  (void)data;
  (void)registry;
  (void)name;
}
static const struct wl_registry_listener registry_listener = {
    .global = registry_global, .global_remove = registry_global_remove};

// --- Public API ---

volatile sig_atomic_t zbar_stop_requested = 0;
volatile sig_atomic_t zbar_reload_requested = 0;

ZbarBar *bar_create(ZbarConfig *config) {
  ZbarBar *bar = calloc(1, sizeof(ZbarBar));
  if (!bar)
    return NULL;
  bar->config = config;
  bar->running = true;
  bar->visible = true;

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
    fprintf(stderr, "zbar: required wayland globals are missing "
                    "(compositor/shm/layer-shell)\n");
    bar_destroy(bar);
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
  bar_apply_exclusive_zone(bar);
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

  /* Cancel any in-flight pactl query before tearing down the event loop. */
  volume_cleanup();

  if (bar->renderer)
    render_destroy(bar->renderer);
  if (bar->buffer)
    wl_buffer_destroy(bar->buffer);
  if (bar->shm_data && bar->shm_size > 0)
    munmap(bar->shm_data, bar->shm_size);
  // ... destroy wl objects
  if (bar->input_region)
    wl_region_destroy(bar->input_region);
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
  free(bar->notify_text);
  free(bar);
}

void bar_redraw(ZbarBar *bar) {
  if (!bar->renderer || !bar->visible)
    return;

  // Nothing changed since the last frame: skip the whole commit.
  int dx, dy, dw, dh;
  if (!render_get_dirty_bounds(bar->renderer, &dx, &dy, &dw, &dh))
    return;

  // Load the configured font before measuring any text (clock width,
  // popup anchors): previously the first frame measured with no face
  // loaded and got a width of 0.
  render_set_font(bar->renderer, bar->config->appearance.font);

  BarLayout layout = bar_compute_layout(bar);
  int bar_h = layout.bar_h;

  render_clear(bar->renderer, 0x00000000);

  // Bar background: RGB from the config, alpha from background_opacity.
  uint32_t bg_rgb = bar->config->appearance.background_color & 0x00FFFFFF;
  uint32_t bg_alpha =
      (uint32_t)(bar->config->appearance.background_opacity * 255 / 100);
  render_rect(bar->renderer, 0, 0, bar->width, bar_h,
              (bg_alpha << 24) | bg_rgb);

  if (layout.popup_x != -1) {
    if (clock_is_open()) {
      clock_draw_calendar(bar->renderer, layout.popup_x, bar_h,
                          CALENDAR_WIDTH, CALENDAR_HEIGHT);
    } else if (volume_is_open()) {
      volume_draw_slider(bar->renderer, layout.popup_x, bar_h,
                         VOLUME_POPUP_WIDTH, VOLUME_POPUP_HEIGHT);
    }
  }

  if (bar->config->appearance.border_width > 0) {
    uint32_t b_col = bar->config->appearance.border_color;
    int b_w = bar->config->appearance.border_width;

    render_rect(bar->renderer, 0, 0, bar->width, b_w, b_col);
    render_rect(bar->renderer, 0, 0, b_w, bar_h, b_col);
    render_rect(bar->renderer, bar->width - b_w, 0, b_w, bar_h, b_col);

    if (layout.popup_x != -1) {
      if (layout.popup_x > 0)
        render_rect(bar->renderer, 0, bar_h - b_w, layout.popup_x, b_w, b_col);
      int right_seg_start = layout.popup_x + layout.popup_w;
      if (right_seg_start < bar->width)
        render_rect(bar->renderer, right_seg_start, bar_h - b_w,
                    bar->width - right_seg_start, b_w, b_col);

      render_rect(bar->renderer, layout.popup_x, bar_h, b_w,
                  bar->height - bar_h, b_col);
      render_rect(bar->renderer, layout.popup_x + layout.popup_w - b_w, bar_h,
                  b_w, bar->height - bar_h, b_col);
      render_rect(bar->renderer, layout.popup_x, bar->height - b_w,
                  layout.popup_w, b_w, b_col);

    } else {
      render_rect(bar->renderer, 0, bar_h - b_w, bar->width, b_w, b_col);
    }
  }

  workspaces_draw(bar->renderer, layout.workspaces_x, 0, bar_h);
  window_title_draw(bar->renderer, layout.title_x, 0, layout.title_w, bar_h);
  integrations_draw(bar->renderer, layout.integrations_x, 0,
                    layout.integrations_w, bar_h);
  clock_draw(bar->renderer, layout.clock_x, 0, bar_h);
  battery_draw(bar->renderer, layout.battery_x, 0, bar_h);
  network_draw(bar->renderer, layout.network_x, 0, bar_h);
  volume_draw(bar->renderer, layout.volume_x, 0, bar_h);

  if (!clock_is_open() && !volume_is_open())
    tooltip_draw(bar->renderer);

  /* Transient notify overlay: replaces the whole bar until it expires. */
  if (bar->notify_text) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    bool expired = now.tv_sec > bar->notify_until.tv_sec ||
                   (now.tv_sec == bar->notify_until.tv_sec &&
                    now.tv_nsec >= bar->notify_until.tv_nsec);
    if (expired) {
      free(bar->notify_text);
      bar->notify_text = NULL;
      render_mark_full_redraw(bar->renderer);
    } else {
      uint32_t bg = bar->config->appearance.background_color;
      render_rect(bar->renderer, 0, 0, bar->width, bar_h,
                  (0xFFu << 24) | (bg & 0x00FFFFFFu));
      int tw = render_text_width(bar->renderer, bar->notify_text);
      int tx = (bar->width - tw) / 2;
      if (tx < 4)
        tx = 4;
      int ty = (bar_h - 16) / 2; /* approximate text height */
      if (ty < 0)
        ty = 0;
      render_text(bar->renderer, tx, ty, bar->notify_text,
                  bar->config->appearance.border_color);
    }
  }

  wl_surface_attach(bar->surface, bar->buffer, 0, 0);
  wl_surface_damage(bar->surface, dx, dy, dw, dh);
  wl_surface_commit(bar->surface);
  render_clear_dirty(bar->renderer);
}

/* ========================================================================== */
/*                    IPC-facing state (visibility/notify/...)                */
/* ========================================================================== */

void bar_set_visible(ZbarBar *bar, int visible) {
  if (!bar)
    return;
  int target = visible ? 1 : 0;
  if (bar->visible == (bool)target)
    return;
  bar->visible = target;

  if (!target) {
    /* Hide: detach the buffer and reserve no exclusive zone. */
    wl_surface_attach(bar->surface, NULL, 0, 0);
    zwlr_layer_surface_v1_set_exclusive_zone(bar->layer_surface, 0);
    wl_surface_commit(bar->surface);
  } else {
    bar_apply_appearance(bar);
  }
  control_emit_visibility_changed(target);
}

int bar_is_visible(ZbarBar *bar) { return bar && bar->visible ? 1 : 0; }

void bar_apply_appearance(ZbarBar *bar) {
  if (!bar)
    return;
  zwlr_layer_surface_v1_set_size(bar->layer_surface, 0,
                                 bar->config->appearance.height);
  zwlr_layer_surface_v1_set_margin(
      bar->layer_surface, bar->config->appearance.gaps_out,
      bar->config->appearance.gaps_out, 0, bar->config->appearance.gaps_out);
  bar_apply_exclusive_zone(bar);
  wl_surface_commit(bar->surface);
  if (bar->renderer)
    render_mark_full_redraw(bar->renderer);
  bar_redraw(bar);
}

void bar_show_notify(ZbarBar *bar, const char *text) {
  if (!bar || !text || !*text)
    return;
  free(bar->notify_text);
  bar->notify_text = strdup(text);
  clock_gettime(CLOCK_MONOTONIC, &bar->notify_until);
  bar->notify_until.tv_sec += 3; /* fixed 3s display window */
  render_mark_full_redraw(bar->renderer);
  bar_redraw(bar);
}

static const char *battery_state_name(BatteryState state) {
  switch (state) {
  case BATTERY_CHARGING:
    return "charging";
  case BATTERY_FULL:
    return "full";
  default:
    return "discharging";
  }
}

static const char *network_status_name(NetworkStatus status) {
  switch (status) {
  case NETWORK_ETHERNET:
    return "ethernet";
  case NETWORK_WIFI_WEAK:
    return "wifi-weak";
  case NETWORK_WIFI_OK:
    return "wifi-ok";
  case NETWORK_WIFI_GOOD:
    return "wifi-good";
  case NETWORK_WIFI_EXCELLENT:
    return "wifi-excellent";
  default:
    return "disconnected";
  }
}

char *bar_widgets_json(ZbarBar *bar) {
  (void)bar;

  /* Every string goes through json_escape(): the network interface name and
   * the clock strings come from the system and a quote would corrupt the
   * JSON consumed by zbar.sock clients. */
  char *time_s = json_escape(clock_get_time());
  char *date_s = json_escape(clock_get_date());
  char *state_s = json_escape(battery_state_name(battery_get_state()));
  char *status_s = json_escape(network_status_name(network_get_status()));
  const char *iface = network_get_interface();
  char *iface_s = json_escape(iface ? iface : "");

  const char *fmt =
      "{\"volume\":{\"level\":%d,\"muted\":%s},"
      "\"battery\":{\"percent\":%d,\"state\":\"%s\"},"
      "\"network\":{\"status\":\"%s\",\"signal\":%d,\"interface\":\"%s\"},"
      "\"clock\":{\"time\":\"%s\",\"date\":\"%s\"}}";

  int needed = snprintf(NULL, 0, fmt, volume_get(),
                        volume_is_muted() ? "true" : "false",
                        battery_get_percent(), state_s ? state_s : "",
                        status_s ? status_s : "", network_get_signal(),
                        iface_s ? iface_s : "", time_s ? time_s : "",
                        date_s ? date_s : "");

  char *json = NULL;
  if (needed >= 0) {
    json = malloc((size_t)needed + 1);
    if (json) {
      snprintf(json, (size_t)needed + 1, fmt, volume_get(),
               volume_is_muted() ? "true" : "false", battery_get_percent(),
               state_s ? state_s : "", status_s ? status_s : "",
               network_get_signal(), iface_s ? iface_s : "",
               time_s ? time_s : "", date_s ? date_s : "");
    }
  }

  free(time_s);
  free(date_s);
  free(state_s);
  free(status_s);
  free(iface_s);
  return json;
}

int bar_run(ZbarBar *bar) {
  while (bar->running && !zbar_stop_requested && !zbar_reload_requested &&
         wl_display_get_error(bar->display) == 0) {
    while (wl_display_prepare_read(bar->display) != 0)
      wl_display_dispatch_pending(bar->display);
    wl_display_flush(bar->display);

    struct pollfd fds[2 + 32];
    int nfds = 0;
    fds[nfds].fd = wl_display_get_fd(bar->display);
    fds[nfds].events = POLLIN;
    fds[nfds].revents = 0;
    nfds++;

    int plugin_fd = integrations_poll_fd();
    if (plugin_fd >= 0) {
      fds[nfds].fd = plugin_fd;
      fds[nfds].events = POLLIN;
      fds[nfds].revents = 0;
      nfds++;
    }

    /* Workspace events: subscribe instead of polling zurin every 100 ms.
     * ws_index stays -1 when the subscription is unavailable. */
    int ws_index = -1;
    int ws_fd = workspaces_poll_fd();
    if (ws_fd >= 0) {
      ws_index = nfds;
      fds[nfds].fd = ws_fd;
      fds[nfds].events = POLLIN;
      fds[nfds].revents = 0;
      nfds++;
    }

    /* Volume queries (pactl) are asynchronous: their read ends join the
     * poll set instead of blocking the UI in popen(). */
    int vol_start = nfds;
    int vol_count = volume_fill_pollfds(
        &fds[vol_start], (int)(sizeof(fds) / sizeof(fds[0])) - nfds);
    nfds += vol_count;

    int ipc_start = nfds;
    int ipc_count = control_fill_pollfds(
        &fds[ipc_start], (int)(sizeof(fds) / sizeof(fds[0])) - nfds);
    nfds += ipc_count;

    int pr = poll(fds, nfds, 100);
    if (pr < 0) {
      wl_display_cancel_read(bar->display);
      if (errno == EINTR)
        continue; /* signal (SIGHUP/SIGUSR1) handled elsewhere */
      fprintf(stderr, "zbar: poll failed: %s\n", strerror(errno));
      break;
    }

    // Only read the display when its own fd is ready: with a plugin fd
    // in the set, poll() may wake up for the plugin alone.
    if (fds[0].revents & (POLLIN | POLLERR | POLLHUP))
      wl_display_read_events(bar->display);
    else
      wl_display_cancel_read(bar->display);
    if (wl_display_dispatch_pending(bar->display) < 0)
      break;

    // Drain plugin output / completion notifications.
    integrations_poll();

    // Drain finished pactl queries.
    volume_poll();

    if (ws_index >= 0 && (fds[ws_index].revents & (POLLIN | POLLHUP)))
      workspaces_handle_events();

    // Serve IPC clients and enforce their idle timeouts.
    if (ipc_count > 0)
      control_process_pollfds(&fds[ipc_start], ipc_count);
    control_tick();

    static struct timespec last = {0, 0};
    static bool volume_initialized = false;
    static bool workspaces_initialized = false;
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
      if (!workspaces_initialized) {
        // Subscribe to zurin workspace events on the first tick; the call
        // also loads the initial list.
        workspaces_init(-1);
        workspaces_initialized = true;
      } else if (workspaces_poll_fd() < 0) {
        // Fallback only: re-subscribe and refresh while no event stream is
        // available (compositor without `subscribe`, or a dropped socket).
        workspaces_init(-1);
      }
      window_title_update();
      clock_update();
      network_update();
      battery_update();
      integrations_update();

      // Tooltips: pick the hovered widget and advance the hover timer,
      // then resize the surface if the tooltip became (in)visible.
      bar_update_tooltips(bar);
      int elapsed_ms = diff_ms > 250 ? 250 : (int)diff_ms;
      tooltip_update(bar->pointer_x, bar->pointer_y, elapsed_ms);

      // Mark the widgets whose displayed value changed; an idle bar
      // produces no damage and bar_redraw() skips the commit.
      bar_mark_changes(bar);

      // Keep committing while a notify overlay is up so its expiry is seen.
      if (bar->notify_text)
        render_mark_full_redraw(bar->renderer);

      if (!bar->visible) {
        /* Hidden: keep widget state fresh, skip all surface work. */
      } else {
        int target_h = bar_desired_height(bar);
        if (bar->height != target_h) {
          zwlr_layer_surface_v1_set_size(bar->layer_surface, bar->width,
                                         target_h);
          bar_apply_exclusive_zone(bar);
          wl_surface_commit(bar->surface);
        } else {
          bar_redraw(bar);
        }
      }
      last = now;
    }
  }
  return zbar_reload_requested ? BAR_RUN_RELOAD : BAR_RUN_STOP;
}

// Getters
struct wl_display *bar_get_display(ZbarBar *bar) { return bar->display; }
int bar_get_width(ZbarBar *bar) { return bar->width; }
int bar_get_height(ZbarBar *bar) { return bar->height; }
