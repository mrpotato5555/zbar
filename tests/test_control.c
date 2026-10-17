/**
 * @file test_control.c
 * @brief Integration test for the zbar control socket (no Wayland needed).
 *
 * Drives control.c through its public API with stub hooks and a real Unix
 * socket client, covering the protocol: version/status/get/set/reload/
 * visibility/notify/widgets/scripts/subscribe and the error paths.
 */

#define _GNU_SOURCE

#include "config.h"
#include "control.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int failures = 0;
static const char *current_test = "";

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      fprintf(stderr, "FAIL %s: %s (line %d)\n", current_test, #cond,          \
              __LINE__);                                                       \
      failures++;                                                              \
    }                                                                          \
  } while (0)

/* ---------------------------------------------------------------- stubs */

static ZbarConfig config;
static int redraw_calls = 0;
static int apply_calls = 0;
static int visibility = 1;
static int reload_calls = 0;
static char notify_text[256];

static void hook_redraw(void) { redraw_calls++; }
static void hook_apply(void) { apply_calls++; }
static void hook_set_visibility(int visible) { visibility = visible; }
static int hook_get_visibility(void) { return visibility; }
static void hook_reload(void) { reload_calls++; }
static void hook_notify(const char *text) {
  snprintf(notify_text, sizeof(notify_text), "%s", text);
}
static char *hook_widgets(void) { return strdup("{\"volume\":{\"level\":40}}"); }

static void setup_config(void) {
  memset(&config, 0, sizeof(config));
  config.appearance.height = 32;
  config.appearance.gaps_out = 8;
  config.appearance.border_width = 2;
  config.appearance.background_opacity = 100;
  config.appearance.border_color = 0xFF1E3A5F;
  config.appearance.background_color = 0xFF0A1628;
  config.appearance.font = strdup("Test Font 11");
  config.scripts.names = calloc(1, sizeof(char *));
  config.scripts.paths = calloc(1, sizeof(char *));
  config.scripts.names[0] = strdup("music");
  config.scripts.paths[0] = strdup("/tmp/music.py");
  config.scripts.count = 1;
}

/* ------------------------------------------------------------- plumbing */

static int connect_client(void) {
  int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0)
    return -1;
  struct sockaddr_un addr;
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/zbar.sock",
           getenv("XDG_RUNTIME_DIR"));
  if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    close(fd);
    return -1;
  }
  return fd;
}

/** One pass of the server side (accept/read/write + timeouts). */
static void service_once(int timeout_ms) {
  struct pollfd fds[8];
  int n = control_fill_pollfds(fds, 8);
  if (n <= 0)
    return;
  int pr = poll(fds, n, timeout_ms);
  if (pr > 0)
    control_process_pollfds(fds, n);
  control_tick();
}

/** Send one command, pump the server, return the reply (newline stripped). */
static int roundtrip(const char *cmd, char *out, size_t out_size) {
  int fd = connect_client();
  if (fd < 0) {
    out[0] = '\0';
    return -1;
  }
  char line[1024];
  snprintf(line, sizeof(line), "%s\n", cmd);
  if (write(fd, line, strlen(line)) < 0) {
    close(fd);
    out[0] = '\0';
    return -1;
  }

  size_t used = 0;
  out[0] = '\0';
  for (int i = 0; i < 100 && used + 1 < out_size; i++) {
    service_once(50);
    struct pollfd p = {.fd = fd, .events = POLLIN};
    if (poll(&p, 1, 50) <= 0)
      continue;
    ssize_t n = read(fd, out + used, out_size - 1 - used);
    if (n <= 0)
      break;
    used += (size_t)n;
    out[used] = '\0';
    if (strchr(out, '\n'))
      break;
  }
  close(fd);
  while (used > 0 && (out[used - 1] == '\n' || out[used - 1] == '\r'))
    out[--used] = '\0';
  return 0;
}

/* ------------------------------------------------------------------ tests */

static void test_version(void) {
  current_test = "version";
  char buf[512];
  roundtrip("version", buf, sizeof(buf));
  CHECK(strstr(buf, "\"protocol\":1") != NULL);
  CHECK(strstr(buf, "\"reload\"") != NULL);
}

static void test_status_and_scripts(void) {
  current_test = "status";
  char buf[512];
  roundtrip("status", buf, sizeof(buf));
  CHECK(strstr(buf, "\"visible\":true") != NULL);
  CHECK(strstr(buf, "\"height\":32") != NULL);
  CHECK(strstr(buf, "\"music\"") != NULL);

  current_test = "scripts";
  roundtrip("scripts", buf, sizeof(buf));
  CHECK(strstr(buf, "\"music\":\"/tmp/music.py\"") != NULL);
}

static void test_appearance(void) {
  current_test = "get appearance";
  char buf[512];
  roundtrip("get appearance", buf, sizeof(buf));
  CHECK(strstr(buf, "\"border_color\":\"#1E3A5F\"") != NULL);
  CHECK(strstr(buf, "\"font\":\"Test Font 11\"") != NULL);

  current_test = "get appearance height";
  roundtrip("get appearance height", buf, sizeof(buf));
  CHECK(strcmp(buf, "{\"key\":\"height\",\"value\":32}") == 0);

  current_test = "set appearance height";
  roundtrip("set appearance height 40", buf, sizeof(buf));
  CHECK(strcmp(buf, "OK") == 0);
  CHECK(config.appearance.height == 40);
  CHECK(apply_calls == 1);

  current_test = "set appearance color";
  roundtrip("set appearance border_color #112233", buf, sizeof(buf));
  CHECK(strcmp(buf, "OK") == 0);
  CHECK(config.appearance.border_color == 0xFF112233);

  current_test = "set appearance font";
  roundtrip("set appearance font New Font 12", buf, sizeof(buf));
  CHECK(strcmp(buf, "OK") == 0);
  CHECK(strcmp(config.appearance.font, "New Font 12") == 0);

  current_test = "set appearance invalid";
  roundtrip("set appearance background_opacity 150", buf, sizeof(buf));
  CHECK(strncmp(buf, "ERR:", 4) == 0);
  CHECK(config.appearance.background_opacity == 100);

  current_test = "set appearance unknown key";
  roundtrip("set appearance nope 1", buf, sizeof(buf));
  CHECK(strncmp(buf, "ERR:", 4) == 0);
}

static void test_visibility_and_notify(void) {
  current_test = "visibility hide";
  char buf[256];
  roundtrip("visibility hide", buf, sizeof(buf));
  CHECK(strcmp(buf, "OK") == 0);
  CHECK(visibility == 0);

  current_test = "visibility toggle";
  roundtrip("visibility toggle", buf, sizeof(buf));
  CHECK(visibility == 1);

  current_test = "notify";
  roundtrip("notify build finished", buf, sizeof(buf));
  CHECK(strcmp(buf, "OK") == 0);
  CHECK(strcmp(notify_text, "build finished") == 0);

  current_test = "reload";
  roundtrip("reload", buf, sizeof(buf));
  CHECK(strcmp(buf, "OK") == 0);
  CHECK(reload_calls == 1);
}

static void test_widgets(void) {
  current_test = "widgets";
  char buf[256];
  roundtrip("widgets", buf, sizeof(buf));
  CHECK(strstr(buf, "\"volume\"") != NULL);
  CHECK(strstr(buf, "\"level\":40") != NULL);
}

static void test_unknown(void) {
  current_test = "unknown command";
  char buf[256];
  roundtrip("nonsense", buf, sizeof(buf));
  CHECK(strncmp(buf, "ERR:", 4) == 0);
}

static void test_subscribe(void) {
  current_test = "subscribe visibility";
  int fd = connect_client();
  CHECK(fd >= 0);
  if (fd < 0)
    return;

  const char *cmd = "subscribe visibility\n";
  CHECK(write(fd, cmd, strlen(cmd)) > 0);

  char buf[512];
  size_t used = 0;
  buf[0] = '\0';
  for (int i = 0; i < 100 && !strchr(buf, '\n'); i++) {
    service_once(50);
    struct pollfd p = {.fd = fd, .events = POLLIN};
    if (poll(&p, 1, 50) <= 0)
      continue;
    ssize_t n = read(fd, buf + used, sizeof(buf) - 1 - used);
    if (n <= 0)
      break;
    used += (size_t)n;
    buf[used] = '\0';
  }
  CHECK(strncmp(buf, "OK subscribed", 13) == 0);

  /* Event only flows because this client subscribed to visibility. */
  control_emit_visibility_changed(0);
  control_emit_config_reloaded(); /* filtered out for this subscriber */

  buf[0] = '\0';
  used = 0;
  for (int i = 0; i < 100 && !strchr(buf, '\n'); i++) {
    service_once(50);
    struct pollfd p = {.fd = fd, .events = POLLIN};
    if (poll(&p, 1, 50) <= 0)
      continue;
    ssize_t n = read(fd, buf + used, sizeof(buf) - 1 - used);
    if (n <= 0)
      break;
    used += (size_t)n;
    buf[used] = '\0';
  }
  CHECK(strstr(buf, "visibility_changed") != NULL);
  CHECK(strstr(buf, "\"visible\":false") != NULL);
  close(fd);
}

int main(void) {
  char runtime_dir[] = "/tmp/zbar-control-test-XXXXXX";
  if (!mkdtemp(runtime_dir)) {
    perror("mkdtemp");
    return 1;
  }
  setenv("XDG_RUNTIME_DIR", runtime_dir, 1);

  setup_config();
  ZbarControlHooks hooks = {
      .config = &config,
      .config_path = "/tmp/zbar-config.toml",
      .request_redraw = hook_redraw,
      .apply_appearance = hook_apply,
      .set_visibility = hook_set_visibility,
      .get_visibility = hook_get_visibility,
      .request_reload = hook_reload,
      .show_notify = hook_notify,
      .widgets_json = hook_widgets,
  };
  if (control_init(&hooks) != 0) {
    fprintf(stderr, "control_init failed\n");
    return 1;
  }

  test_version();
  test_status_and_scripts();
  test_appearance();
  test_visibility_and_notify();
  test_widgets();
  test_unknown();
  test_subscribe();

  control_shutdown();
  rmdir(runtime_dir);

  if (failures) {
    fprintf(stderr, "%d control test(s) failed\n", failures);
    return 1;
  }
  printf("control: all tests passed\n");
  return 0;
}
