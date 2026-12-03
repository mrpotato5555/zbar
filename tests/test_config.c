/**
 * @file test_config.c
 * @brief Config defaults and [layout] table parsing tests for zbar.
 */

#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      failures++;                                                              \
    }                                                                          \
  } while (0)

/* Write `text` to a temporary file and return its path (static buffer). */
static const char *write_tmp_config(const char *text) {
  static char path[64];
  snprintf(path, sizeof(path), "/tmp/zbar-test-config-XXXXXX");
  int fd = mkstemp(path);
  if (fd < 0)
    return NULL;
  size_t len = strlen(text);
  if (write(fd, text, len) != (ssize_t)len) {
    close(fd);
    return NULL;
  }
  close(fd);
  return path;
}

static void test_defaults(void) {
  ZbarConfig config = {0};
  config_load(&config, "/nonexistent/zbar/config.toml");

  CHECK(config.appearance.height == 32);
  CHECK(config.layout.margin == 20);
  CHECK(config.layout.widget_gap == 15);
  CHECK(config.layout.integrations_width == 400);
  CHECK(config.layout.title_x == 300);
  CHECK(config.appearance.border_color == 0xFF3B82F6u);

  config_free(&config);
}

static void test_layout_table(void) {
  const char *path = write_tmp_config("[layout]\n"
                                      "margin = 8\n"
                                      "widget_gap = 4\n"
                                      "integrations_width = 320\n"
                                      "title_x = 210\n");
  CHECK(path != NULL);
  if (!path)
    return;

  ZbarConfig config = {0};
  config_load(&config, path);
  unlink(path);

  CHECK(config.layout.margin == 8);
  CHECK(config.layout.widget_gap == 4);
  CHECK(config.layout.integrations_width == 320);
  CHECK(config.layout.title_x == 210);

  config_free(&config);
}

static void test_layout_clamped(void) {
  const char *path = write_tmp_config("[layout]\n"
                                      "margin = -50\n"
                                      "widget_gap = 99999\n");
  CHECK(path != NULL);
  if (!path)
    return;

  ZbarConfig config = {0};
  config_load(&config, path);
  unlink(path);

  CHECK(config.layout.margin == 0);
  CHECK(config.layout.widget_gap == 500);

  config_free(&config);
}

int main(void) {
  test_defaults();
  test_layout_table();
  test_layout_clamped();

  if (failures) {
    fprintf(stderr, "%d config test(s) failed\n", failures);
    return 1;
  }
  printf("config tests: OK\n");
  return 0;
}
