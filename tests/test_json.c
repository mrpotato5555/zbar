#include "json_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond)                                                           \
  do {                                                                        \
    if (!(cond)) {                                                            \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
      failures++;                                                             \
    }                                                                         \
  } while (0)

static void check_string(const char *json, const char *key,
                         const char *want) {
  char *got = json_get_string(json, key);
  int same =
      (got == NULL && want == NULL) ||
      (got != NULL && want != NULL && strcmp(got, want) == 0);
  if (!same) {
    fprintf(stderr, "FAIL string %s [%s]: got %s, want %s\n", json, key,
            got ? got : "(null)", want ? want : "(null)");
    failures++;
  }
  free(got);
}

int main(void) {
  const char *ws =
      "{\"id\":1,\"name\":\"firefox\",\"monitor\":\"DP-1\",\"active\":true}";

  CHECK(json_get_int(ws, "id") == 1);
  check_string(ws, "name", "firefox");
  check_string(ws, "monitor", "DP-1");
  CHECK(json_get_bool(ws, "active") == 1);
  CHECK(json_get_bool(ws, "missing") == 0);

  // Whitespace around the colon.
  const char *spaced = "{ \"id\" : 7 , \"name\" : \"term\" }";
  CHECK(json_get_int(spaced, "id") == 7);
  check_string(spaced, "name", "term");

  // Key names inside string values must not match.
  const char *tricky =
      "{\"title\":\"id: 99, active: true\",\"id\":3,\"active\":false}";
  CHECK(json_get_int(tricky, "id") == 3);
  CHECK(json_get_bool(tricky, "active") == 0);
  check_string(tricky, "title", "id: 99, active: true");

  // Escapes and \uXXXX decoding.
  check_string("{\"t\":\"say \\\"hi\\\"\"}", "t", "say \"hi\"");
  check_string("{\"p\":\"a\\\\b\\n\"}", "p", "a\\b\n");
  check_string("{\"u\":\"caf\\u00e9\"}", "u", "café");

  // Missing keys.
  check_string(ws, "nope", NULL);
  CHECK(json_get_int(ws, "nope") == 0);

  // Counting.
  const char *list = "[{\"id\":1},{\"id\":2},{\"id\":3}]";
  CHECK(json_count_key(list, "id") == 3);
  CHECK(json_count_key("[]", "id") == 0);

  // json_escape(): quotes, backslashes and control characters.
  char *escaped = json_escape("say \"hi\" \\ ok\n\t");
  CHECK(escaped && strcmp(escaped, "say \\\"hi\\\" \\\\ ok\\n\\t") == 0);
  free(escaped);
  escaped = json_escape("plain");
  CHECK(escaped && strcmp(escaped, "plain") == 0);
  free(escaped);
  escaped = json_escape("");
  CHECK(escaped && escaped[0] == '\0');
  free(escaped);

  if (failures == 0) {
    printf("test_json: all checks passed\n");
    return 0;
  }
  fprintf(stderr, "test_json: %d failure(s)\n", failures);
  return 1;
}
