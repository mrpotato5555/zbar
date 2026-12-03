/**
 * @file test_color.c
 * @brief Colour parsing/formatting tests for the ecosystem spec
 *        (docs/design-system.md in the Zurin repository: alpha last).
 */

#include "config.h"
#include <stdio.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      failures++;                                                              \
    }                                                                          \
  } while (0)

static void expect(const char *input, uint32_t want) {
  uint32_t got = 0;
  if (config_parse_color_checked(input, &got) != 0) {
    fprintf(stderr, "FAIL: '%s' rejected\n", input);
    failures++;
    return;
  }
  if (got != want) {
    fprintf(stderr, "FAIL: '%s' -> 0x%08X, want 0x%08X\n", input, got, want);
    failures++;
  }
}

static void expect_invalid(const char *input) {
  uint32_t got = 0xDEADBEEF;
  if (config_parse_color_checked(input, &got) == 0) {
    fprintf(stderr, "FAIL: '%s' accepted as 0x%08X\n", input, got);
    failures++;
  }
  if (got != 0xDEADBEEF) {
    fprintf(stderr, "FAIL: '%s' modified the output on failure\n", input);
    failures++;
  }
}

int main(void) {
  /* Six digits: opaque. */
  expect("#3B82F6", 0xFF3B82F6);
  expect("3B82F6", 0xFF3B82F6);
  expect("0x3B82F6", 0xFF3B82F6);

  /* Eight digits: RRGGBBAA, alpha last. */
  expect("#3B82F6FF", 0xFF3B82F6);
  expect("#1E3A5F80", 0x801E3A5F);
  expect("0x1E3A5F80", 0x801E3A5F);
  expect("#00000000", 0x00000000);

  /* Lowercase input is accepted. */
  expect("#3b82f6", 0xFF3B82F6);

  /* Invalid input is rejected and leaves the caller's value untouched. */
  expect_invalid("");
  expect_invalid("#12345");
  expect_invalid("#1234567");
  expect_invalid("#GGGGGG");
  expect_invalid("0x");
  expect_invalid("#AARRGGBB");

  if (failures) {
    fprintf(stderr, "%d colour test(s) failed\n", failures);
    return 1;
  }
  printf("colour tests: OK\n");
  return 0;
}
