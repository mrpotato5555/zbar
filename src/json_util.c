#include "json_util.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Minimal JSON field extraction for the flat objects Zurin returns.
// Finds "key" as an object key (not as a substring inside a string
// value), tolerates whitespace around the colon and decodes the common
// string escapes.

static const char *json_skip_ws(const char *p) {
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
    p++;
  return p;
}

static const char *json_value(const char *json, const char *key) {
  size_t klen = strlen(key);
  const char *p = json;

  while ((p = strchr(p, '"')) != NULL) {
    const char *k = p + 1;
    size_t i = 0;
    while (i < klen && k[i] == key[i])
      i++;
    if (i == klen && k[i] == '"') {
      const char *colon = json_skip_ws(k + klen + 1);
      if (*colon == ':')
        return json_skip_ws(colon + 1);
    }
    p++;
  }
  return NULL;
}

static int json_hex_digit(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

static void utf8_append(char *buf, size_t cap, size_t *used, uint32_t cp) {
  if (*used + 4 >= cap)
    return;
  if (cp < 0x80) {
    buf[(*used)++] = (char)cp;
  } else if (cp < 0x800) {
    buf[(*used)++] = (char)(0xC0 | (cp >> 6));
    buf[(*used)++] = (char)(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    buf[(*used)++] = (char)(0xE0 | (cp >> 12));
    buf[(*used)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
    buf[(*used)++] = (char)(0x80 | (cp & 0x3F));
  } else {
    buf[(*used)++] = (char)(0xF0 | (cp >> 18));
    buf[(*used)++] = (char)(0x80 | ((cp >> 12) & 0x3F));
    buf[(*used)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
    buf[(*used)++] = (char)(0x80 | (cp & 0x3F));
  }
}

char *json_get_string(const char *json, const char *key) {
  const char *p = json_value(json, key);
  if (!p || *p != '"')
    return NULL;
  p++;

  size_t cap = strlen(p) + 1;
  char *result = malloc(cap);
  if (!result)
    return NULL;
  size_t used = 0;

  while (*p && *p != '"') {
    if (*p == '\\' && p[1]) {
      p++;
      char esc = *p++;
      switch (esc) {
      case '"':
        result[used++] = '"';
        break;
      case '\\':
        result[used++] = '\\';
        break;
      case '/':
        result[used++] = '/';
        break;
      case 'b':
        result[used++] = '\b';
        break;
      case 'f':
        result[used++] = '\f';
        break;
      case 'n':
        result[used++] = '\n';
        break;
      case 'r':
        result[used++] = '\r';
        break;
      case 't':
        result[used++] = '\t';
        break;
      case 'u': {
        uint32_t cp = 0;
        int ok = 1;
        for (int i = 0; i < 4; i++) {
          int d = json_hex_digit(p[i]);
          if (d < 0) {
            ok = 0;
            break;
          }
          cp = (cp << 4) | (uint32_t)d;
        }
        if (ok) {
          p += 4;
          utf8_append(result, cap, &used, cp);
        }
        break;
      }
      default:
        result[used++] = esc;
        break;
      }
    } else {
      result[used++] = *p++;
    }
  }

  result[used] = '\0';
  return result;
}

int json_get_int(const char *json, const char *key) {
  const char *p = json_value(json, key);
  if (!p)
    return 0;
  return atoi(p);
}

int json_get_bool(const char *json, const char *key) {
  const char *p = json_value(json, key);
  if (!p)
    return 0;
  return strncmp(p, "true", 4) == 0;
}

int json_count_key(const char *json, const char *key) {
  int count = 0;
  const char *p = json;
  while ((p = json_value(p, key)) != NULL) {
    count++;
    p++;
  }
  return count;
}

char *json_escape(const char *s) {
  if (!s)
    s = "";

  size_t cap = 64;
  char *out = malloc(cap);
  if (!out)
    return NULL;

  size_t n = 0;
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
    case '\b': esc = "\\b"; esc_len = 2; break;
    case '\f': esc = "\\f"; esc_len = 2; break;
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
