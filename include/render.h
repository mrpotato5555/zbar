#ifndef ZBAR_RENDER_H
#define ZBAR_RENDER_H

#include <ft2build.h>
#include <pixman.h>
#include <stdbool.h>
#include <stdint.h>
#include FT_FREETYPE_H

typedef struct {
  pixman_image_t *image;
  FT_Library ft_lib;
  FT_Face ft_face;          // Current face
  FT_Face ft_face_fallback; // Fallback face (Emoji)
  FT_Face ft_face_symbols;  // Fallback for Nerd Fonts/Symbols
  char *current_font_name;
  int width;
  int height;
  uint32_t *buffer; // Pointer to raw pixels
} ZbarRender;

// Init/Cleanup
int render_global_init(void);
void render_global_cleanup(void);

// Create a renderer for a buffer
ZbarRender *render_create(uint32_t *buffer, int width, int height, int stride);
void render_destroy(ZbarRender *r);

// Drawing primitives
void render_clear(ZbarRender *r, uint32_t color);
void render_rect(ZbarRender *r, int x, int y, int w, int h, uint32_t color);
void render_rect_outline(ZbarRender *r, int x, int y, int w, int h,
                         uint32_t color, int thickness);
void render_circle(ZbarRender *r, int cx, int cy, int radius, uint32_t color,
                   bool filled);

// Text
// Returns width of drawn text
int render_text(ZbarRender *r, int x, int y, const char *text, uint32_t color);
int render_text_width(ZbarRender *r, const char *text);
// Set font (load via fontconfig)
int render_set_font(ZbarRender *r, const char *font_name);

#endif
