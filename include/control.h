#ifndef ZBAR_CONTROL_H
#define ZBAR_CONTROL_H

#include "config.h"
#include <poll.h>

/** Control-socket protocol version reported by `version`/`status` (bumped on
 *  breaking command/event changes). */
#define ZBAR_CONTROL_PROTOCOL 1

/** Program version reported by the control socket. */
#ifndef ZBAR_VERSION
#define ZBAR_VERSION "0.2.0"
#endif

/** Callbacks into the bar/main wiring control commands to real state.
 *  `config` is required; a NULL callback makes the related command fail
 *  with `ERR: unsupported`. */
typedef struct {
  ZbarConfig *config;             /**< live config (set appearance mutates it) */
  const char *config_path;        /**< reported by `status` */
  void (*request_redraw)(void);
  void (*apply_appearance)(void); /**< re-apply size/margins (gaps_out, height) */
  void (*set_visibility)(int visible);
  int (*get_visibility)(void);    /**< 1 visible, 0 hidden */
  void (*request_reload)(void);   /**< triggers the SIGHUP-style reload path */
  void (*show_notify)(const char *text);
  char *(*widgets_json)(void);    /**< malloc'd JSON; caller frees */
} ZbarControlHooks;

/** Create $XDG_RUNTIME_DIR/zbar.sock (0600 + SO_PEERCRED). Returns 0 on
 *  success, -1 when disabled (no XDG_RUNTIME_DIR, socket error, ...). */
int control_init(const ZbarControlHooks *hooks);

/** Close the socket and every client. */
void control_shutdown(void);

/** Append the listen/client fds to a poll set; returns how many were added.
 *  Call control_process_pollfds() with the same slice after poll() returns. */
int control_fill_pollfds(struct pollfd *fds, int max);

/** Handle readiness for the slice returned by control_fill_pollfds(). */
void control_process_pollfds(struct pollfd *fds, int count);

/** Enforce idle timeouts; call once per event-loop pass. */
void control_tick(void);

/** Push events to subscribed clients (no-op without subscribers). */
void control_emit_config_reloaded(void);
void control_emit_visibility_changed(int visible);

#endif // ZBAR_CONTROL_H
