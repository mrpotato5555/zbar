/**
 * @file control.c
 * @brief Line-based control socket: $XDG_RUNTIME_DIR/zbar.sock
 *
 * Follows the zurin IPC conventions: one command per line, JSON or OK/ERR
 * replies, mode 0600 plus SO_PEERCRED, 5s idle timeout for one-shot clients
 * and a `subscribe` streaming mode. The listen/client fds are integrated
 * into the bar's poll() loop (control_fill_pollfds/control_process_pollfds).
 */

#define _GNU_SOURCE

#include "control.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define CONTROL_TIMEOUT_S 5
#define CONTROL_BUF 2048

typedef struct ControlClient {
  struct ControlClient *next;
  int fd;
  char buf[CONTROL_BUF];
  size_t len;
  char *reply; /* pending output (malloc'd) */
  size_t reply_len, reply_sent;
  int subscribed;    /* streaming events; no idle timeout */
  int ev_visibility; /* subscribe filter bits */
  int ev_config;
  time_t deadline; /* one-shot idle deadline */
} ControlClient;

static ZbarControlHooks hooks = {0};
static int listen_fd = -1;
static ControlClient *clients = NULL;

static int fd_set_nonblock_cloexec(int fd);

/* ========================================================================== */
/*                                  Helpers                                   */
/* ========================================================================== */

/** Escape ", \ and control characters for JSON string values (malloc'd). */
static char *json_escape(const char *s) {
  if (!s)
    s = "";
  size_t cap = 64, n = 0;
  char *out = malloc(cap);
  if (!out)
    return NULL;
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    const char *esc = NULL;
    char hexbuf[8];
    size_t esc_len = 0;
    switch (*p) {
    case '"': esc = "\\\""; esc_len = 2; break;
    case '\\': esc = "\\\\"; esc_len = 2; break;
    case '\n': esc = "\\n"; esc_len = 2; break;
    case '\r': esc = "\\r"; esc_len = 2; break;
    case '\t': esc = "\\t"; esc_len = 2; break;
    default:
      if (*p < 0x20) {
        snprintf(hexbuf, sizeof(hexbuf), "\\u%04x", *p);
        esc = hexbuf;
        esc_len = 6;
      }
      break;
    }
    size_t add = esc ? esc_len : 1;
    if (n + add + 1 > cap) {
      cap = cap * 2 + 64;
      char *tmp = realloc(out, cap);
      if (!tmp) {
        free(out);
        return NULL;
      }
      out = tmp;
    }
    if (esc)
      memcpy(out + n, esc, esc_len);
    else
      out[n] = (char)*p;
    n += add;
  }
  out[n] = '\0';
  return out;
}

static char *ctrl_asprintf(const char *fmt, ...) {
  va_list ap, ap2;
  va_start(ap, fmt);
  va_copy(ap2, ap);
  int len = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (len < 0) {
    va_end(ap2);
    return NULL;
  }
  char *out = malloc((size_t)len + 1);
  if (out)
    vsnprintf(out, (size_t)len + 1, fmt, ap2);
  va_end(ap2);
  return out;
}

/** Parse "#RRGGBB" (opaque) or "#AARRGGBB" into ARGB. 0 on failure. */
static int parse_color(const char *value, uint32_t *out) {
  if (!value || value[0] != '#')
    return -1;
  size_t len = strlen(value + 1);
  if (len != 6 && len != 8)
    return -1;
  char *end = NULL;
  unsigned long v = strtoul(value + 1, &end, 16);
  if (!end || *end != '\0')
    return -1;
  *out = (len == 6) ? (0xFF000000u | (uint32_t)v) : (uint32_t)v;
  return 0;
}

/** Format ARGB as "#RRGGBB" (or "#AARRGGBB" when translucent). */
static void format_color(uint32_t argb, char *out, size_t out_size) {
  if ((argb >> 24) == 0xFF)
    snprintf(out, out_size, "#%06X", argb & 0x00FFFFFFu);
  else
    snprintf(out, out_size, "#%08X", argb);
}

/* ========================================================================== */
/*                              Client plumbing                               */
/* ========================================================================== */

static ControlClient *find_client(int fd) {
  for (ControlClient *c = clients; c; c = c->next)
    if (c->fd == fd)
      return c;
  return NULL;
}

static void client_drop(ControlClient *c) {
  ControlClient **slot = &clients;
  while (*slot && *slot != c)
    slot = &(*slot)->next;
  if (*slot)
    *slot = c->next;
  if (c->fd >= 0)
    close(c->fd);
  free(c->reply);
  free(c);
}

/** Queue data for the client's next write. Returns 0 on success. */
static int client_send(ControlClient *c, const char *data) {
  size_t len = strlen(data);
  if (len == 0)
    return 0;
  char *tmp = realloc(c->reply, c->reply_len + len + 1);
  if (!tmp)
    return -1;
  c->reply = tmp;
  memcpy(c->reply + c->reply_len, data, len);
  c->reply_len += len;
  c->reply[c->reply_len] = '\0';
  return 0;
}

/** Push as much of the pending reply as the socket accepts. */
static void client_flush(ControlClient *c) {
  while (c->reply && c->reply_sent < c->reply_len) {
    ssize_t n = send(c->fd, c->reply + c->reply_sent, c->reply_len - c->reply_sent,
                     MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
        return; /* retry on the next writable wake-up */
      client_drop(c);
      return;
    }
    if (n == 0) {
      client_drop(c);
      return;
    }
    c->reply_sent += (size_t)n;
  }
  if (c->subscribed) {
    /* Subscribers stay connected: reset the buffer for the next events. */
    free(c->reply);
    c->reply = NULL;
    c->reply_len = c->reply_sent = 0;
    return;
  }
  client_drop(c); /* one-shot: reply drained, close */
}

static void client_timeout_check(time_t now) {
  ControlClient *c = clients;
  while (c) {
    ControlClient *next = c->next;
    if (!c->subscribed && c->deadline && now >= c->deadline)
      client_drop(c);
    c = next;
  }
}

/* ========================================================================== */
/*                              Command handlers                              */
/* ========================================================================== */

static void reply_ok(ControlClient *c) { client_send(c, "OK\n"); }

static void reply_err(ControlClient *c, const char *message) {
  char *buf = ctrl_asprintf("ERR: %s\n", message);
  if (buf) {
    client_send(c, buf);
    free(buf);
  } else {
    client_send(c, "ERR: out of memory\n");
  }
}

static void cmd_version(ControlClient *c) {
  char buf[192];
  snprintf(buf, sizeof(buf),
           "{\"version\":\"%s\",\"protocol\":%d,\"capabilities\":"
           "[\"reload\",\"appearance\",\"visibility\",\"notify\",\"widgets\","
           "\"scripts\",\"subscribe\"]}\n",
           ZBAR_VERSION, ZBAR_CONTROL_PROTOCOL);
  client_send(c, buf);
}

static void cmd_status(ControlClient *c) {
  char *path = json_escape(hooks.config_path ? hooks.config_path : "");
  char *buf = ctrl_asprintf(
      "{\"version\":\"%s\",\"protocol\":%d,\"visible\":%s,\"height\":%d,"
      "\"config\":\"%s\",\"scripts\":[",
      ZBAR_VERSION, ZBAR_CONTROL_PROTOCOL,
      (hooks.get_visibility && hooks.get_visibility()) ? "true" : "false",
      hooks.config ? hooks.config->appearance.height : 0, path ? path : "");
  free(path);
  if (!buf) {
    reply_err(c, "out of memory");
    return;
  }
  client_send(c, buf);
  free(buf);

  int first = 1;
  if (hooks.config) {
    for (int i = 0; i < hooks.config->scripts.count; i++) {
      char *name = json_escape(hooks.config->scripts.names[i]);
      char *item = ctrl_asprintf("%s\"%s\"", first ? "" : ",", name ? name : "");
      free(name);
      if (item) {
        client_send(c, item);
        free(item);
      }
      first = 0;
    }
  }
  client_send(c, "]}\n");
}

static void cmd_get_appearance(ControlClient *c, const char *key) {
  if (!hooks.config) {
    reply_err(c, "config unavailable");
    return;
  }
  ZbarAppearance *a = &hooks.config->appearance;
  char c1[16], c2[16];
  format_color(a->border_color, c1, sizeof(c1));
  format_color(a->background_color, c2, sizeof(c2));

  if (!key || !*key) {
    char *buf = ctrl_asprintf(
        "{\"height\":%d,\"gaps_out\":%d,\"border_width\":%d,"
        "\"background_opacity\":%d,\"border_color\":\"%s\","
        "\"background_color\":\"%s\",\"font\":\"%s\"}\n",
        a->height, a->gaps_out, a->border_width, a->background_opacity, c1, c2,
        a->font ? a->font : "");
    if (buf) {
      client_send(c, buf);
      free(buf);
    } else {
      reply_err(c, "out of memory");
    }
    return;
  }

  char buf[512];
  if (strcmp(key, "height") == 0)
    snprintf(buf, sizeof(buf), "{\"key\":\"height\",\"value\":%d}\n", a->height);
  else if (strcmp(key, "gaps_out") == 0)
    snprintf(buf, sizeof(buf), "{\"key\":\"gaps_out\",\"value\":%d}\n",
             a->gaps_out);
  else if (strcmp(key, "border_width") == 0)
    snprintf(buf, sizeof(buf), "{\"key\":\"border_width\",\"value\":%d}\n",
             a->border_width);
  else if (strcmp(key, "background_opacity") == 0)
    snprintf(buf, sizeof(buf),
             "{\"key\":\"background_opacity\",\"value\":%d}\n",
             a->background_opacity);
  else if (strcmp(key, "border_color") == 0)
    snprintf(buf, sizeof(buf), "{\"key\":\"border_color\",\"value\":\"%s\"}\n",
             c1);
  else if (strcmp(key, "background_color") == 0)
    snprintf(buf, sizeof(buf),
             "{\"key\":\"background_color\",\"value\":\"%s\"}\n", c2);
  else if (strcmp(key, "font") == 0)
    snprintf(buf, sizeof(buf), "{\"key\":\"font\",\"value\":\"%s\"}\n",
             a->font ? a->font : "");
  else {
    reply_err(c, "unknown appearance key");
    return;
  }
  client_send(c, buf);
}

static void cmd_set_appearance(ControlClient *c, char *args) {
  if (!hooks.config) {
    reply_err(c, "config unavailable");
    return;
  }
  char *key = strtok(args, " ");
  char *value = strtok(NULL, "");
  if (!key || !value) {
    reply_err(c, "usage: set appearance <key> <value>");
    return;
  }
  while (*value == ' ')
    value++;

  ZbarAppearance *a = &hooks.config->appearance;
  int layout_changed = 0;

  if (strcmp(key, "height") == 0) {
    int v = atoi(value);
    if (v < 1 || v > 1000) {
      reply_err(c, "height must be 1-1000");
      return;
    }
    a->height = v;
    layout_changed = 1;
  } else if (strcmp(key, "gaps_out") == 0) {
    int v = atoi(value);
    if (v < 0 || v > 500) {
      reply_err(c, "gaps_out must be 0-500");
      return;
    }
    a->gaps_out = v;
    layout_changed = 1;
  } else if (strcmp(key, "border_width") == 0) {
    int v = atoi(value);
    if (v < 0 || v > 100) {
      reply_err(c, "border_width must be 0-100");
      return;
    }
    a->border_width = v;
  } else if (strcmp(key, "background_opacity") == 0) {
    int v = atoi(value);
    if (v < 0 || v > 100) {
      reply_err(c, "background_opacity must be 0-100");
      return;
    }
    a->background_opacity = v;
  } else if (strcmp(key, "border_color") == 0 ||
             strcmp(key, "background_color") == 0) {
    uint32_t color;
    if (parse_color(value, &color) < 0) {
      reply_err(c, "color must be #RRGGBB or #AARRGGBB");
      return;
    }
    if (strcmp(key, "border_color") == 0)
      a->border_color = color;
    else
      a->background_color = color;
  } else if (strcmp(key, "font") == 0) {
    char *old = a->font;
    a->font = strdup(value);
    free(old);
  } else {
    reply_err(c, "unknown appearance key (height, gaps_out, border_width, "
                 "background_opacity, border_color, background_color, font)");
    return;
  }

  if (layout_changed && hooks.apply_appearance)
    hooks.apply_appearance();
  else if (hooks.request_redraw)
    hooks.request_redraw();
  reply_ok(c);
}

static void cmd_reload(ControlClient *c) {
  if (!hooks.request_reload) {
    reply_err(c, "unsupported");
    return;
  }
  hooks.request_reload();
  reply_ok(c);
}

static void cmd_visibility(ControlClient *c, char *args) {
  if (!hooks.set_visibility || !hooks.get_visibility) {
    reply_err(c, "unsupported");
    return;
  }
  if (!args) {
    reply_err(c, "usage: visibility show|hide|toggle");
    return;
  }
  int target;
  if (strcmp(args, "show") == 0)
    target = 1;
  else if (strcmp(args, "hide") == 0)
    target = 0;
  else if (strcmp(args, "toggle") == 0)
    target = !hooks.get_visibility();
  else {
    reply_err(c, "usage: visibility show|hide|toggle");
    return;
  }
  hooks.set_visibility(target);
  reply_ok(c);
}

static void cmd_notify(ControlClient *c, char *args) {
  if (!hooks.show_notify) {
    reply_err(c, "unsupported");
    return;
  }
  if (!args || !*args) {
    reply_err(c, "usage: notify <text>");
    return;
  }
  hooks.show_notify(args);
  reply_ok(c);
}

static void cmd_widgets(ControlClient *c) {
  if (!hooks.widgets_json) {
    reply_err(c, "unsupported");
    return;
  }
  char *json = hooks.widgets_json();
  if (!json) {
    reply_err(c, "out of memory");
    return;
  }
  client_send(c, json);
  client_send(c, "\n");
  free(json);
}

static void cmd_scripts(ControlClient *c) {
  client_send(c, "{");
  int first = 1;
  if (hooks.config) {
    for (int i = 0; i < hooks.config->scripts.count; i++) {
      char *name = json_escape(hooks.config->scripts.names[i]);
      char *path = json_escape(hooks.config->scripts.paths[i]);
      char *item = ctrl_asprintf("%s\"%s\":\"%s\"", first ? "" : ", ",
                                 name ? name : "", path ? path : "");
      free(name);
      free(path);
      if (item) {
        client_send(c, item);
        free(item);
      }
      first = 0;
    }
  }
  client_send(c, "}\n");
}

static void cmd_subscribe(ControlClient *c, char *args) {
  c->ev_visibility = 0;
  c->ev_config = 0;
  int all = (args == NULL || *args == '\0');
  if (all) {
    c->ev_visibility = c->ev_config = 1;
  } else {
    char *tok = strtok(args, " ,");
    while (tok) {
      if (strcmp(tok, "all") == 0)
        c->ev_visibility = c->ev_config = 1;
      else if (strcmp(tok, "visibility") == 0)
        c->ev_visibility = 1;
      else if (strcmp(tok, "config") == 0)
        c->ev_config = 1;
      else {
        char *msg = ctrl_asprintf("unknown event '%s'", tok);
        if (msg) {
          reply_err(c, msg);
          free(msg);
        } else {
          reply_err(c, "bad event");
        }
        return;
      }
      tok = strtok(NULL, " ,");
    }
  }
  c->subscribed = 1;
  c->deadline = 0; /* streaming clients have no idle timeout */
  client_send(c, "OK subscribed\n");
}

/** Dispatch one complete request line. */
static void process_command(ControlClient *c, char *line) {
  char *cmd = strtok(line, " ");
  char *args = strtok(NULL, "");

  if (!cmd) {
    reply_err(c, "empty command");
    return;
  }

  if (strcmp(cmd, "version") == 0)
    cmd_version(c);
  else if (strcmp(cmd, "status") == 0)
    cmd_status(c);
  else if (strcmp(cmd, "get") == 0 && args &&
           strncmp(args, "appearance", 10) == 0)
    cmd_get_appearance(c, args[10] == ' ' ? args + 11 : "");
  else if (strcmp(cmd, "set") == 0 && args &&
           strncmp(args, "appearance", 10) == 0)
    cmd_set_appearance(c, args + 10);
  else if (strcmp(cmd, "scripts") == 0)
    cmd_scripts(c);
  else if (strcmp(cmd, "widgets") == 0)
    cmd_widgets(c);
  else if (strcmp(cmd, "reload") == 0)
    cmd_reload(c);
  else if (strcmp(cmd, "visibility") == 0)
    cmd_visibility(c, args);
  else if (strcmp(cmd, "notify") == 0)
    cmd_notify(c, args);
  else if (strcmp(cmd, "subscribe") == 0)
    cmd_subscribe(c, args);
  else
    reply_err(c, "unknown command");
}

/** Handle one readable client: accumulate, then process the first line. */
static void client_read(ControlClient *c) {
  if (c->len >= sizeof(c->buf) - 1) {
    reply_err(c, "command too long");
    return;
  }
  ssize_t n = recv(c->fd, c->buf + c->len, sizeof(c->buf) - 1 - c->len, 0);
  if (n < 0) {
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
      return;
    client_drop(c);
    return;
  }
  if (n == 0) {
    /* EOF: treat buffered text as the complete request (no trailing \n). */
    if (c->len > 0) {
      if (c->buf[c->len - 1] == '\r')
        c->len--;
      c->buf[c->len] = '\0';
      process_command(c, c->buf);
      client_flush(c);
      return;
    }
    client_drop(c);
    return;
  }

  c->len += (size_t)n;
  char *nl = memchr(c->buf, '\n', c->len);
  if (!nl)
    return; /* wait for more */

  size_t line_len = (size_t)(nl - c->buf);
  if (line_len > 0 && c->buf[line_len - 1] == '\r')
    c->buf[line_len - 1] = '\0';
  else
    c->buf[line_len] = '\0';
  if (line_len + 1 < c->len)
    fprintf(stderr, "zbar control: discarding %zu pipelined bytes\n",
            c->len - line_len - 1);

  process_command(c, c->buf);
  client_flush(c);
}

/* ========================================================================== */
/*                                   Public                                   */
/* ========================================================================== */

static int peer_allowed(int fd) {
#ifdef SO_PEERCRED
  struct ucred cred;
  socklen_t len = sizeof(cred);
  if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) < 0)
    return -1;
  return cred.uid == getuid() ? 0 : -1;
#else
  (void)fd;
  return 0;
#endif
}

int control_init(const ZbarControlHooks *h) {
  if (!h || !h->config)
    return -1;
  hooks = *h;

  const char *runtime_dir = getenv("XDG_RUNTIME_DIR");
  if (!runtime_dir) {
    fprintf(stderr,
            "zbar control: XDG_RUNTIME_DIR not set, control socket disabled\n");
    return -1;
  }

  struct sockaddr_un addr;
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  if (snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/zbar.sock",
               runtime_dir) >= (int)sizeof(addr.sun_path)) {
    fprintf(stderr, "zbar control: socket path too long\n");
    return -1;
  }

  listen_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (listen_fd < 0) {
    perror("zbar control: socket");
    return -1;
  }
  unlink(addr.sun_path);
  if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    perror("zbar control: bind");
    close(listen_fd);
    listen_fd = -1;
    return -1;
  }
  if (chmod(addr.sun_path, 0600) < 0)
    fprintf(stderr, "zbar control: chmod: %s\n", strerror(errno));
  if (listen(listen_fd, 16) < 0) {
    perror("zbar control: listen");
    close(listen_fd);
    listen_fd = -1;
    return -1;
  }

  printf("zbar control: listening on %s\n", addr.sun_path);
  return 0;
}

void control_shutdown(void) {
  while (clients)
    client_drop(clients);
  if (listen_fd >= 0) {
    close(listen_fd);
    listen_fd = -1;
    const char *runtime_dir = getenv("XDG_RUNTIME_DIR");
    if (runtime_dir) {
      char path[256];
      snprintf(path, sizeof(path), "%s/zbar.sock", runtime_dir);
      unlink(path);
    }
  }
}

int control_fill_pollfds(struct pollfd *fds, int max) {
  if (listen_fd < 0)
    return 0;
  int count = 0;
  if (count < max) {
    fds[count].fd = listen_fd;
    fds[count].events = POLLIN;
    fds[count].revents = 0;
    count++;
  }
  for (ControlClient *c = clients; c && count < max; c = c->next) {
    fds[count].fd = c->fd;
    fds[count].events = POLLIN;
    if (c->reply && c->reply_sent < c->reply_len)
      fds[count].events |= POLLOUT;
    fds[count].revents = 0;
    count++;
  }
  return count;
}

static void accept_clients(void) {
  for (;;) {
    int fd = accept(listen_fd, NULL, NULL);
    if (fd < 0) {
      if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
        perror("zbar control: accept");
      return;
    }
    if (fd_set_nonblock_cloexec(fd) < 0 || peer_allowed(fd) < 0) {
      close(fd);
      continue;
    }
    ControlClient *c = calloc(1, sizeof(*c));
    if (!c) {
      close(fd);
      continue;
    }
    c->fd = fd;
    c->deadline = time(NULL) + CONTROL_TIMEOUT_S;
    c->next = clients;
    clients = c;
  }
}

void control_process_pollfds(struct pollfd *fds, int count) {
  for (int i = 0; i < count; i++) {
    short revents = fds[i].revents;
    if (!revents)
      continue;
    if (fds[i].fd == listen_fd) {
      if (revents & POLLIN)
        accept_clients();
      continue;
    }
    ControlClient *c = find_client(fds[i].fd);
    if (!c)
      continue;
    if (revents & (POLLERR | POLLHUP | POLLNVAL)) {
      client_drop(c);
      continue;
    }
    if (revents & POLLOUT) {
      client_flush(c);
      c = find_client(fds[i].fd); /* flush may have closed it */
      if (!c)
        continue;
    }
    if (revents & POLLIN)
      client_read(c);
  }
}

void control_tick(void) { client_timeout_check(time(NULL)); }

/** Deliver one event line to every matching subscriber. */
static void broadcast(int visibility_event, const char *json) {
  ControlClient *c = clients;
  while (c) {
    ControlClient *next = c->next;
    int wanted = visibility_event ? c->ev_visibility : c->ev_config;
    if (c->subscribed && wanted) {
      if (client_send(c, json) < 0 || client_send(c, "\n") < 0) {
        client_drop(c);
        c = next;
        continue;
      }
      client_flush(c);
    }
    c = next;
  }
}

void control_emit_config_reloaded(void) {
  broadcast(0, "{\"event\":\"config_reloaded\"}");
}

void control_emit_visibility_changed(int visible) {
  char buf[64];
  snprintf(buf, sizeof(buf),
           "{\"event\":\"visibility_changed\",\"visible\":%s}",
           visible ? "true" : "false");
  broadcast(1, buf);
}

/* ========================================================================== */
/*                                  Util                                      */
/* ========================================================================== */

static int fd_set_nonblock_cloexec(int fd) {
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
    return -1;
  if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0)
    return -1;
  return 0;
}
