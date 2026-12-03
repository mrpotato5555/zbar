#ifndef ZBAR_CONFIG_H
#define ZBAR_CONFIG_H

#include <stdint.h>

typedef struct {
    int height;
    int gaps_out;
    int border_width;
    int background_opacity; // 0-100, 100 = fully opaque
    uint32_t border_color;
    uint32_t background_color;
    char *font;
} ZbarAppearance;

/** Geometry knobs from the [layout] table. */
typedef struct {
    int margin;             // outer padding on both sides (px)
    int widget_gap;         // gap between right-side widgets (px)
    int integrations_width; // width reserved for plugin output (px)
    int title_x;            // left edge of the window-title area (px)
} ZbarLayout;

typedef struct {
    char **names;
    char **paths;
    int count;
} ZbarScripts;

typedef struct {
    ZbarAppearance appearance;
    ZbarLayout layout;
    ZbarScripts scripts;
} ZbarConfig;

// Parse config file and return config struct
// Returns 0 on success, -1 on error
int config_load(ZbarConfig *config, const char *path);

// Free config resources
void config_free(ZbarConfig *config);

// Get default config path (~/.config/zbar/config.toml)
const char *config_get_default_path(void);

// Parse hex color string to uint32_t (ARGB format)
uint32_t config_parse_color(const char *hex);

// Parse a color string into 0xAARRGGBB; accepts #RRGGBB[AA], RRGGBB[AA] and
// the 0x prefix (alpha last). Returns 0 on success, -1 on invalid input.
int config_parse_color_checked(const char *hex, uint32_t *out);

#endif // ZBAR_CONFIG_H
