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

// Get bar dimensions
int bar_get_width(ZbarBar *bar);
int bar_get_height(ZbarBar *bar);

// Get Wayland display for event integration
struct wl_display *bar_get_display(ZbarBar *bar);

#endif // ZBAR_BAR_H
