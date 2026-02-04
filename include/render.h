#ifndef ZBAR_RENDER_H
#define ZBAR_RENDER_H

#include <ft2build.h>
#include <pixman.h>
#include <stdbool.h>
#include <stdint.h>
#include FT_FREETYPE_H

// Glyph cache entry
#define GLYPH_CACHE_SIZE 512

// Dirty rect tracking
#define MAX_DIRTY_RECTS 16

typedef struct {
  int x, y, width, height;
  bool valid;
} DirtyRect;

typedef struct {
  uint32_t codepoint;
  int font_size;
  pixman_image_t *glyph_img;
  int width;
  int height;
  int bitmap_left;
  int bitmap_top;
  int advance;
  bool is_color; // For emoji
  bool valid;
} GlyphCacheEntry;

typedef struct {
  pixman_image_t *image;
  FT_Library ft_lib;
  FT_Face ft_face;          // Current face
  FT_Face ft_face_fallback; // Fallback face (Emoji)
  FT_Face ft_face_symbols;  // Fallback for Nerd Fonts/Symbols
  char *current_font_name;
  int current_font_size;
  int width;
  int height;
  uint32_t *buffer; // Pointer to raw pixels
  GlyphCacheEntry glyph_cache[GLYPH_CACHE_SIZE];

  // Dirty rect tracking
  DirtyRect dirty_rects[MAX_DIRTY_RECTS];
  int dirty_rect_count;
  bool full_redraw;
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

// Dirty rect management
void render_mark_dirty(ZbarRender *r, int x, int y, int w, int h);
void render_mark_full_redraw(ZbarRender *r);
void render_clear_dirty(ZbarRender *r);
bool render_is_dirty(ZbarRender *r, int x, int y, int w, int h);
int render_get_dirty_bounds(ZbarRender *r, int *x, int *y, int *w, int *h);

#endif
