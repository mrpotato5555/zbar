#ifndef ZBAR_BAR_H
#define ZBAR_BAR_H

#include "config.h"
#include "render.h"
#include <signal.h>
#include <stdbool.h>
#include <wayland-client.h>

typedef struct ZbarBar ZbarBar;

// Set to 1 by a signal handler; the event loop exits on its next pass so
// teardown happens in normal context (wayland calls are not safe inside
// a signal handler).
extern volatile sig_atomic_t zbar_stop_requested;

// Set to 1 by SIGHUP; bar_run() returns BAR_RUN_RELOAD so main can re-read
// the config and start a fresh bar instance.
extern volatile sig_atomic_t zbar_reload_requested;

// bar_run() return codes
#define BAR_RUN_STOP 0
#define BAR_RUN_RELOAD 1

// Create bar instance
ZbarBar *bar_create(ZbarConfig *config);

// Destroy bar instance
void bar_destroy(ZbarBar *bar);

// Run main event loop
int bar_run(ZbarBar *bar);

// Request redraw
void bar_redraw(ZbarBar *bar);

// Visibility (IPC): hide detaches the buffer and drops the exclusive zone.
void bar_set_visible(ZbarBar *bar, int visible);
int bar_is_visible(ZbarBar *bar);

// Live appearance re-apply (IPC set appearance: size/margins).
void bar_apply_appearance(ZbarBar *bar);

// Transient overlay message shown centered for ~3s (IPC notify).
void bar_show_notify(ZbarBar *bar, const char *text);

// Live widget state as JSON (malloc'd; caller frees).
char *bar_widgets_json(ZbarBar *bar);

// Get bar dimensions
int bar_get_width(ZbarBar *bar);
int bar_get_height(ZbarBar *bar);

// Get Wayland display for event integration
struct wl_display *bar_get_display(ZbarBar *bar);

#endif // ZBAR_BAR_H
