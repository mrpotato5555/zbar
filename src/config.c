#include "config.h"
#include "toml/toml.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static char default_path[512] = {0};

/**
 * Parse a colour string into 0xAARRGGBB.
 *
 * Canonical format: `#RRGGBBAA` (alpha last), see docs/design-system.md in
 * the Zurin repository. `#RRGGBB`, `RRGGBB`, `RRGGBBAA` and the `0x` prefix
 * are accepted; a missing alpha means opaque. Returns 0 on success and leaves
 * `out` untouched on failure so callers can keep the previous value.
 */
int config_parse_color_checked(const char *hex, uint32_t *out) {
  if (!hex || !*hex || !out)
    return -1;

  const char *p = hex;
  if (p[0] == '#')
    p++;
  else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
    p += 2;

  size_t len = strlen(p);
  if (len != 6 && len != 8)
    return -1;
  for (size_t i = 0; i < len; i++) {
    if (!isxdigit((unsigned char)p[i]))
      return -1;
  }

  unsigned long v = strtoul(p, NULL, 16);
  uint32_t a = 0xFF;
  if (len == 8) {
    a = (uint32_t)(v & 0xFF);
    v >>= 8;
  }
  *out = (a << 24) | ((uint32_t)v & 0x00FFFFFFu);
  return 0;
}

uint32_t config_parse_color(const char *hex) {
  uint32_t out = 0xFF000000; /* opaque black fallback for legacy callers */
  config_parse_color_checked(hex, &out);
  return out;
}

const char *config_get_default_path(void) {
  if (default_path[0] == '\0') {
    const char *home = getenv("HOME");
    if (home) {
      snprintf(default_path, sizeof(default_path),
               "%s/.config/zbar/config.toml", home);
    }
  }
  return default_path;
}

static int clamp_int(int value, int min, int max) {
  if (value < min)
    return min;
  if (value > max)
    return max;
  return value;
}

static void set_defaults(ZbarConfig *config) {
  config->appearance.height = 32;
  config->appearance.gaps_out = 8;
  config->appearance.border_width = 2;
  config->appearance.background_opacity = 100;
  config->appearance.border_color = config_parse_color("#3B82F6");
  config->appearance.background_color = config_parse_color("#000000");
  config->appearance.font = strdup("Monospace 14");

  config->layout.margin = 20;
  config->layout.widget_gap = 15;
  config->layout.integrations_width = 400;
  config->layout.title_x = 300;

  config->scripts.names = NULL;
  config->scripts.paths = NULL;
  config->scripts.count = 0;
}

int config_load(ZbarConfig *config, const char *path) {
  set_defaults(config);

  FILE *fp = fopen(path, "r");
  if (!fp) {
    fprintf(stderr, "zbar: config not found at %s, using defaults\n", path);
    return 0;
  }

  char errbuf[256];
  toml_table_t *root = toml_parse_file(fp, errbuf, sizeof(errbuf));
  fclose(fp);

  if (!root) {
    fprintf(stderr, "zbar: config parse error: %s\n", errbuf);
    return -1;
  }

  toml_table_t *appearance = toml_table_in(root, "appearance");
  if (appearance) {
    toml_datum_t val;

    val = toml_int_in(appearance, "height");
    if (val.ok)
      config->appearance.height = (int)val.u.i;

    val = toml_int_in(appearance, "gaps_out");
    if (val.ok)
      config->appearance.gaps_out = (int)val.u.i;

    val = toml_int_in(appearance, "border_width");
    if (val.ok)
      config->appearance.border_width = (int)val.u.i;

    val = toml_int_in(appearance, "background_opacity");
    if (val.ok) {
      int opacity = (int)val.u.i;
      if (opacity < 0)
        opacity = 0;
      if (opacity > 100)
        opacity = 100;
      config->appearance.background_opacity = opacity;
    }

    val = toml_string_in(appearance, "border_color");
    if (val.ok) {
      if (config_parse_color_checked(val.u.s, &config->appearance.border_color) <
          0)
        fprintf(stderr,
                "zbar: invalid border_color '%s' (expected #RRGGBB or "
                "#RRGGBBAA), keeping default\n",
                val.u.s);
      free(val.u.s);
    }

    val = toml_string_in(appearance, "background_color");
    if (val.ok) {
      if (config_parse_color_checked(val.u.s,
                                     &config->appearance.background_color) < 0)
        fprintf(stderr,
                "zbar: invalid background_color '%s' (expected #RRGGBB or "
                "#RRGGBBAA), keeping default\n",
                val.u.s);
      free(val.u.s);
    }

    val = toml_string_in(appearance, "font");
    if (val.ok) {
      free(config->appearance.font);
      config->appearance.font = val.u.s;
    }
  }

  // Reject values that would break layout maths or buffer allocation.
  config->appearance.height = clamp_int(config->appearance.height, 1, 256);
  config->appearance.gaps_out = clamp_int(config->appearance.gaps_out, 0, 256);
  config->appearance.border_width =
      clamp_int(config->appearance.border_width, 0, 32);
  config->appearance.background_opacity =
      clamp_int(config->appearance.background_opacity, 0, 100);

  /* [layout]: geometry knobs that used to be hard-coded in bar.c. */
  toml_table_t *layout = toml_table_in(root, "layout");
  if (layout) {
    toml_datum_t val;

    val = toml_int_in(layout, "margin");
    if (val.ok)
      config->layout.margin = clamp_int((int)val.u.i, 0, 1000);

    val = toml_int_in(layout, "widget_gap");
    if (val.ok)
      config->layout.widget_gap = clamp_int((int)val.u.i, 0, 500);

    val = toml_int_in(layout, "integrations_width");
    if (val.ok)
      config->layout.integrations_width = clamp_int((int)val.u.i, 0, 4096);

    val = toml_int_in(layout, "title_x");
    if (val.ok)
      config->layout.title_x = clamp_int((int)val.u.i, 0, 4096);
  }

  toml_table_t *scripts = toml_table_in(root, "scripts");
  if (scripts) {
    int n = toml_table_nkval(scripts);
    if (n > 0) {
      config->scripts.names = calloc(n, sizeof(char *));
      config->scripts.paths = calloc(n, sizeof(char *));
      config->scripts.count = 0;

      for (int i = 0;; i++) {
        const char *key = toml_key_in(scripts, i);
        if (!key)
          break;

        toml_datum_t val = toml_string_in(scripts, key);
        if (val.ok) {
          config->scripts.names[config->scripts.count] = strdup(key);

          char *raw = val.u.s;
          char final_path[512] = {0};

          if (raw[0] == '/') {
            strncpy(final_path, raw, sizeof(final_path) - 1);
          } else {
            const char *home = getenv("HOME");
            if (home) {
              char p[512];
              snprintf(p, sizeof(p), "%s/.config/zbar/scripts/%s", home, raw);
              if (access(p, F_OK) == 0) {
                strncpy(final_path, p, sizeof(final_path) - 1);
              }
            }

            if (final_path[0] == 0) {
              // Installed layout: <prefix>/bin/zbar -> <prefix>/share/zbar/scripts
              char exe_path[512] = {0};
              ssize_t len =
                  readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
              if (len > 0) {
                exe_path[len] = '\0';
                char *last_slash = strrchr(exe_path, '/');
                if (last_slash) {
                  *last_slash = '\0'; // exe dir: <prefix>/bin
                  char p[1024];
                  snprintf(p, sizeof(p), "%s/../share/zbar/scripts/%s",
                           exe_path, raw);
                  if (access(p, F_OK) == 0) {
                    strncpy(final_path, p, sizeof(final_path) - 1);
                  }
                }
              }
            }

            if (final_path[0] == 0) {
              char p[512];
              snprintf(p, sizeof(p), "./scripts/%s", raw);
              strncpy(final_path, p, sizeof(final_path) - 1);
            }
          }

          free(raw);
          config->scripts.paths[config->scripts.count] = strdup(final_path);
          config->scripts.count++;
        }
      }
    }
  }

  toml_free(root);
  return 0;
}

void config_free(ZbarConfig *config) {
  free(config->appearance.font);

  for (int i = 0; i < config->scripts.count; i++) {
    free(config->scripts.names[i]);
    free(config->scripts.paths[i]);
  }
  free(config->scripts.names);
  free(config->scripts.paths);
}
