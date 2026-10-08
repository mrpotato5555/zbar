#include "ipc.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

// Shared connection, reused by every helper below when the caller passes
// fd < 0. Opening a fresh socket per call (as the widgets used to do on
// every 100ms tick) meant ~20 connect/close cycles per second.
static int persistent_fd = -1;

#define ZURIN_RECV_TIMEOUT_MS 500
#define ZURIN_MAX_RESPONSE (64 * 1024)

int zurin_connect(void) {
  const char *runtime = getenv("XDG_RUNTIME_DIR");
  if (!runtime) {
    fprintf(stderr, "zbar: XDG_RUNTIME_DIR not set\n");
    return -1;
  }

  char path[256];
  snprintf(path, sizeof(path), "%s/zurin.sock", runtime);

  int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) {
    perror("zbar: socket");
    return -1;
  }

  struct sockaddr_un addr = {0};
  addr.sun_family = AF_UNIX;
  strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);

  if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    perror("zbar: connect to zurin.sock");
    close(fd);
    return -1;
  }

  // Never let a stuck compositor block the UI thread forever.
  struct timeval tv = {.tv_sec = 0,
                       .tv_usec = ZURIN_RECV_TIMEOUT_MS * 1000};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  return fd;
}

// Returns a usable socket: the caller's fd when >= 0, otherwise the
// shared connection (lazily created).
static int zurin_acquire_fd(int fd) {
  if (fd >= 0)
    return fd;
  if (persistent_fd < 0)
    persistent_fd = zurin_connect();
  return persistent_fd;
}

// Drop the shared connection so the next call reconnects. A failed or
// incomplete read may have left the line-based stream desynchronized.
static void zurin_forget(void) {
  if (persistent_fd >= 0) {
    close(persistent_fd);
    persistent_fd = -1;
  }
}

// Send a command on the shared connection, reconnecting once on failure.
static char *zurin_query(int fd, const char *cmd) {
  int sock = zurin_acquire_fd(fd);
  if (sock < 0)
    return NULL;

  char *response = zurin_command(sock, cmd);
  if (!response && fd < 0) {
    zurin_forget();
    sock = zurin_acquire_fd(fd);
    if (sock < 0)
      return NULL;
    response = zurin_command(sock, cmd);
  }
  return response;
}

void zurin_disconnect(int fd) {
  if (fd >= 0) {
    close(fd);
  }
}

char *zurin_command(int fd, const char *cmd) {
  if (fd < 0 || !cmd)
    return NULL;

  // Zurin's IPC protocol is line-based: commands must end with '\n',
  // otherwise the server waits for more input until its 5s timeout.
  char cmd_buf[512];
  int len = snprintf(cmd_buf, sizeof(cmd_buf), "%s\n", cmd);
  if (len < 0 || (size_t)len >= sizeof(cmd_buf))
    return NULL;

  size_t sent = 0;
  while (sent < (size_t)len) {
    ssize_t n = send(fd, cmd_buf + sent, (size_t)len - sent, MSG_NOSIGNAL);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0) {
      return NULL;
    }
    sent += (size_t)n;
  }

  // Read until the terminating newline: a single recv() can split (or
  // truncate) a response.
  size_t cap = 4096;
  char *buf = malloc(cap);
  if (!buf)
    return NULL;
  size_t used = 0;

  for (;;) {
    if (used + 1 >= cap) {
      if (cap >= ZURIN_MAX_RESPONSE) {
        free(buf);
        return NULL;
      }
      size_t new_cap = cap * 2;
      char *grown = realloc(buf, new_cap);
      if (!grown) {
        free(buf);
        return NULL;
      }
      buf = grown;
      cap = new_cap;
    }

    ssize_t n = recv(fd, buf + used, cap - used - 1, 0);
    if (n < 0 && errno == EINTR)
      continue;
    if (n < 0) {
      // Timeout or error: whatever we have is an incomplete response.
      free(buf);
      return NULL;
    }
    if (n == 0)
      break; // Server closed the connection; use what we have.

    used += (size_t)n;
    buf[used] = '\0';
    if (memchr(buf, '\n', used))
      break;
  }

  if (used == 0) {
    free(buf);
    return NULL;
  }

  buf[used] = '\0';
  return buf;
}

static char *json_get_string(const char *json, const char *key) {
  char search[128];
  snprintf(search, sizeof(search), "\"%s\":\"", key);

  const char *start = strstr(json, search);
  if (!start)
    return NULL;

  start += strlen(search);
  const char *end = strchr(start, '"');
  if (!end)
    return NULL;

  size_t len = end - start;
  char *result = malloc(len + 1);
  if (result) {
    memcpy(result, start, len);
    result[len] = '\0';
  }
  return result;
}

static int json_get_int(const char *json, const char *key) {
  char search[128];
  snprintf(search, sizeof(search), "\"%s\":", key);

  const char *start = strstr(json, search);
  if (!start)
    return 0;

  start += strlen(search);
  return atoi(start);
}

static int json_get_bool(const char *json, const char *key) {
  char search[128];
  snprintf(search, sizeof(search), "\"%s\":", key);

  const char *start = strstr(json, search);
  if (!start)
    return 0;

  start += strlen(search);
  while (*start == ' ')
    start++;

  return strncmp(start, "true", 4) == 0;
}

int zurin_get_workspaces(int fd, ZurinWorkspaceList *list) {
  if (!list)
    return -1;

  char *response = zurin_query(fd, "workspaces");
  if (!response)
    return -1;

  int count = 0;
  const char *p = response;
  while ((p = strstr(p, "\"id\":")) != NULL) {
    count++;
    p++;
  }

  if (count == 0) {
    free(response);
    list->items = NULL;
    list->count = 0;
    return 0;
  }

  list->items = calloc(count, sizeof(ZurinWorkspace));
  list->count = count;

  p = response;
  for (int i = 0; i < count; i++) {
    const char *obj_start = strchr(p, '{');
    if (!obj_start)
      break;

    const char *obj_end = strchr(obj_start, '}');
    if (!obj_end)
      break;

    size_t obj_len = obj_end - obj_start + 1;
    char *obj = malloc(obj_len + 1);
    memcpy(obj, obj_start, obj_len);
    obj[obj_len] = '\0';

    list->items[i].id = json_get_int(obj, "id");
    list->items[i].name = json_get_string(obj, "name");
    list->items[i].monitor = json_get_string(obj, "monitor");
    list->items[i].active = json_get_bool(obj, "active");

    free(obj);
    p = obj_end + 1;
  }

  free(response);
  return 0;
}

void zurin_free_workspaces(ZurinWorkspaceList *list) {
  if (!list)
    return;

  for (int i = 0; i < list->count; i++) {
    free(list->items[i].name);
    free(list->items[i].monitor);
  }
  free(list->items);
  list->items = NULL;
  list->count = 0;
}

int zurin_set_workspace(int fd, int n) {
  char cmd[64];
  snprintf(cmd, sizeof(cmd), "workspace set %d", n);

  char *response = zurin_query(fd, cmd);
  if (!response)
    return -1;

  int ok = strncmp(response, "OK", 2) == 0;
  free(response);

  return ok ? 0 : -1;
}

int zurin_get_focused(int fd, ZurinWindow *window) {
  if (!window)
    return -1;

  char *response = zurin_query(fd, "show-focus");
  if (!response)
    return -1;

  window->id = json_get_string(response, "id");
  window->title = json_get_string(response, "title");
  window->app_id = json_get_string(response, "appid");

  free(response);
  return 0;
}

void zurin_free_window(ZurinWindow *window) {
  if (!window)
    return;
  free(window->id);
  free(window->title);
  free(window->app_id);
  window->id = NULL;
  window->title = NULL;
  window->app_id = NULL;
}
