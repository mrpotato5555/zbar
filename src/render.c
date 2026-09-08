#include "render.h"
#include <fontconfig/fontconfig.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FT_Library ft_library = NULL;

int render_global_init(void) {
  if (FT_Init_FreeType(&ft_library)) {
    fprintf(stderr, "zbar: Could not init freetype library\n");
    return -1;
  }
  return 0;
}

void render_global_cleanup(void) {
  if (ft_library) {
    FT_Done_FreeType(ft_library);
    ft_library = NULL;
  }
}

ZbarRender *render_create(uint32_t *buffer, int width, int height, int stride) {
  ZbarRender *r = calloc(1, sizeof(ZbarRender));
  r->width = width;
  r->height = height;
  r->buffer = buffer;

  // Create pixman wrapper for the main buffer
  r->image = pixman_image_create_bits(PIXMAN_a8r8g8b8, width, height,
                                      (uint32_t *)buffer, stride);

  r->ft_lib = ft_library;
  return r;
}

// Glyph cache helpers
static void glyph_buffer_destroy(pixman_image_t *image, void *data) {
  (void)image;
  free(data);
}

static void glyph_cache_clear(ZbarRender *r) {
  for (int i = 0; i < GLYPH_CACHE_SIZE; i++) {
    if (r->glyph_cache[i].valid && r->glyph_cache[i].glyph_img) {
      pixman_image_unref(r->glyph_cache[i].glyph_img);
    }
    r->glyph_cache[i].valid = false;
  }
}

static GlyphCacheEntry *glyph_cache_lookup(ZbarRender *r, uint32_t codepoint) {
  uint32_t idx = codepoint % GLYPH_CACHE_SIZE;
  GlyphCacheEntry *entry = &r->glyph_cache[idx];
  if (entry->valid && entry->codepoint == codepoint &&
      entry->font_size == r->current_font_size) {
    return entry;
  }
  return NULL;
}

static GlyphCacheEntry *glyph_cache_insert(ZbarRender *r, uint32_t codepoint,
                                           pixman_image_t *img, int width,
                                           int height, int bitmap_left,
                                           int bitmap_top, int advance,
                                           bool is_color) {
  uint32_t idx = codepoint % GLYPH_CACHE_SIZE;
  GlyphCacheEntry *entry = &r->glyph_cache[idx];

  // Evict old entry if present
  if (entry->valid && entry->glyph_img) {
    pixman_image_unref(entry->glyph_img);
  }

  entry->codepoint = codepoint;
  entry->font_size = r->current_font_size;
  entry->glyph_img = img;
  entry->width = width;
  entry->height = height;
  entry->bitmap_left = bitmap_left;
  entry->bitmap_top = bitmap_top;
  entry->advance = advance;
  entry->is_color = is_color;
  entry->valid = true;

  return entry;
}

void render_destroy(ZbarRender *r) {
  if (!r)
    return;
  glyph_cache_clear(r);
  if (r->image)
    pixman_image_unref(r->image);
  if (r->ft_face)
    FT_Done_Face(r->ft_face);
  if (r->ft_face_fallback)
    FT_Done_Face(r->ft_face_fallback);
  if (r->ft_face_symbols)
    FT_Done_Face(r->ft_face_symbols);
  if (r->current_font_name)
    free(r->current_font_name);
  free(r);
}

void render_clear(ZbarRender *r, uint32_t color) {
  pixman_color_t c;
  c.alpha = ((color >> 24) & 0xFF) * 257;
  c.red = ((color >> 16) & 0xFF) * 257;
  c.green = ((color >> 8) & 0xFF) * 257;
  c.blue = (color & 0xFF) * 257;

  pixman_box32_t box = {0, 0, r->width, r->height};
  pixman_image_fill_boxes(PIXMAN_OP_SRC, r->image, &c, 1, &box);
}

void render_rect(ZbarRender *r, int x, int y, int w, int h, uint32_t color) {
  pixman_color_t c;
  c.alpha = ((color >> 24) & 0xFF) * 257;
  c.red = ((color >> 16) & 0xFF) * 257;
  c.green = ((color >> 8) & 0xFF) * 257;
  c.blue = (color & 0xFF) * 257;

  pixman_box32_t box = {x, y, x + w, y + h};
  pixman_image_fill_boxes(PIXMAN_OP_OVER, r->image, &c, 1, &box);
}

void render_rect_outline(ZbarRender *r, int x, int y, int w, int h,
                         uint32_t color, int thickness) {
  render_rect(r, x, y, w, thickness, color);                 // Top
  render_rect(r, x, y + h - thickness, w, thickness, color); // Bottom
  render_rect(r, x, y, thickness, h, color);                 // Left
  render_rect(r, x + w - thickness, y, thickness, h, color); // Right
}

// Simple pixel plotter with alpha blending for anti-aliased circle
static void plot(ZbarRender *r, int x, int y, uint32_t color, double alpha) {
  if (x < 0 || x >= r->width || y < 0 || y >= r->height)
    return;

  // buffer is ARGB
  // Alpha blending: src over dst
  // result = src * alpha + dst * (1 - alpha)

  uint32_t src = color;
  uint32_t dst =
      r->buffer[y * r->width + x]; // Simplified stride assumption (width)
  // Actually stride might include padding.
  // Better rely on Pixman? No, single pixel is heavy for pixman calls.
  // Let's assume stride == width * 4 for now or use stride from struct?
  // Wait, create_bits takes stride in BYTES.
  // My buffer pointer is uint32_t*.
  // So index = y * (stride / 4) + x.
  int stride_u32 = pixman_image_get_stride(r->image) / 4;
  dst = r->buffer[y * stride_u32 + x];

  double src_a = ((src >> 24) & 0xFF) / 255.0 * alpha;
  double src_r = ((src >> 16) & 0xFF) / 255.0;
  double src_g = ((src >> 8) & 0xFF) / 255.0;
  double src_b = (src & 0xFF) / 255.0;

  double dst_a = ((dst >> 24) & 0xFF) / 255.0;
  double dst_r = ((dst >> 16) & 0xFF) / 255.0;
  double dst_g = ((dst >> 8) & 0xFF) / 255.0;
  double dst_b = (dst & 0xFF) / 255.0;

  double out_a = src_a + dst_a * (1.0 - src_a);
  if (out_a <= 0.0)
    return;

  double out_r = (src_r * src_a + dst_r * dst_a * (1.0 - src_a)) / out_a;
  double out_g = (src_g * src_a + dst_g * dst_a * (1.0 - src_a)) / out_a;
  double out_b = (src_b * src_a + dst_b * dst_a * (1.0 - src_a)) / out_a;

  r->buffer[y * stride_u32 + x] =
      ((uint32_t)(out_a * 255.0) << 24) | ((uint32_t)(out_r * 255.0) << 16) |
      ((uint32_t)(out_g * 255.0) << 8) | (uint32_t)(out_b * 255.0);
}

void render_circle(ZbarRender *r, int cx, int cy, int radius, uint32_t color,
                   bool filled) {
  int x0 = cx - radius - 1;
  int y0 = cy - radius - 1;
  int x1 = cx + radius + 1;
  int y1 = cy + radius + 1;

  double r_sq = radius * radius;
  double r_inner_sq =
      (radius - 1.0) * (radius - 1.0); // For stroke thickness ~1px

  for (int y = y0; y <= y1; y++) {
    for (int x = x0; x <= x1; x++) {
      double dist_sq = (x - cx) * (x - cx) + (y - cy) * (y - cy);

      if (filled) {
        if (dist_sq < r_sq) {
          // Anti-aliasing at edge
          double alpha = 1.0;
          if (dist_sq > (radius - 1.0) * (radius - 1.0)) {
            double dist = sqrt(dist_sq);
            alpha = 1.0 - (dist - (radius - 1.0)); // simple falloff
          }
          if (alpha < 0)
            alpha = 0;
          if (alpha > 1)
            alpha = 1;
          plot(r, x, y, color, alpha);
        }
      } else {
        // Outline
        // Not implemented perfectly here without more math, fallback to simple
        // loop: Actually stroke: |dist - radius| < 0.5 or 1.0
      }
    }
  }

  // Stroke specific simple loop (Bresenham-like or scanline)
  if (!filled) {
    // Naive implementation for ring
    // Better: iterate box again
    for (int y = y0; y <= y1; y++) {
      for (int x = x0; x <= x1; x++) {
        double dist = sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
        double diff = fabs(dist - radius);
        if (diff < 1.0) {
          plot(r, x, y, color, 1.0 - diff);
        }
      }
    }
  }
}

// --- Text ---

// Font path cache to avoid repeated fontconfig lookups
#define FONT_PATH_CACHE_SIZE 16

typedef struct {
  char *font_name;
  char *path;
} FontPathCacheEntry;

static FontPathCacheEntry font_path_cache[FONT_PATH_CACHE_SIZE];
static int font_path_cache_count = 0;

static char *find_font_path(const char *name) {
  // Check cache first
  for (int i = 0; i < font_path_cache_count; i++) {
    if (font_path_cache[i].font_name &&
        strcmp(font_path_cache[i].font_name, name) == 0) {
      return font_path_cache[i].path ? strdup(font_path_cache[i].path) : NULL;
    }
  }

  // Cache miss - look up via fontconfig
  FcConfig *config = FcInitLoadConfigAndFonts();
  FcPattern *pat = FcNameParse((const FcChar8 *)name);
  FcConfigSubstitute(config, pat, FcMatchPattern);
  FcDefaultSubstitute(pat);

  FcResult result;
  FcPattern *font = FcFontMatch(config, pat, &result);

  char *path = NULL;
  if (font) {
    FcChar8 *file = NULL;
    if (FcPatternGetString(font, FC_FILE, 0, &file) == FcResultMatch) {
      path = strdup((char *)file);
    }
    FcPatternDestroy(font);
  }

  FcPatternDestroy(pat);
  FcConfigDestroy(config);

  // Add to cache if space available
  if (font_path_cache_count < FONT_PATH_CACHE_SIZE) {
    font_path_cache[font_path_cache_count].font_name = strdup(name);
    font_path_cache[font_path_cache_count].path = path ? strdup(path) : NULL;
    font_path_cache_count++;
  }

  return path;
}

int render_set_font(ZbarRender *r, const char *font_name) {
  char name[256];
  int size = 11;

  const char *last_space = strrchr(font_name, ' ');
  if (last_space) {
    char *endptr;
    long parsed_size = strtol(last_space + 1, &endptr, 10);

    if (*endptr == '\0' && parsed_size > 0) {
      size = (int)parsed_size;
      int name_len = last_space - font_name;
      if (name_len >= sizeof(name))
        name_len = sizeof(name) - 1;
      strncpy(name, font_name, name_len);
      name[name_len] = '\0';
    } else {
      strncpy(name, font_name, sizeof(name) - 1);
      name[sizeof(name) - 1] = '\0';
    }
  } else {
    strncpy(name, font_name, sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
  }

  if (r->ft_face && r->current_font_name &&
      strcmp(r->current_font_name, font_name) == 0) {
    return 0;
  }

  if (r->ft_face) {
    FT_Done_Face(r->ft_face);
    r->ft_face = NULL;
  }
  if (r->current_font_name)
    free(r->current_font_name);

  char *path = find_font_path(name);
  if (!path) {
    path = find_font_path("Sans");
    if (!path)
      return -1;
  }

  if (FT_New_Face(r->ft_lib, path, 0, &r->ft_face)) {
    free(path);
    return -1;
  }
  free(path);

  FT_Set_Pixel_Sizes(r->ft_face, 0, size);
  r->current_font_name = strdup(font_name);
  r->current_font_size = size;
  glyph_cache_clear(r); // Invalidate cache on font change

  if (!r->ft_face_fallback) {
    char *fb_path = find_font_path("Noto Color Emoji");
    if (!fb_path)
      fb_path = find_font_path("Noto Emoji");
    if (fb_path) {
      FT_New_Face(r->ft_lib, fb_path, 0, &r->ft_face_fallback);
      FT_Set_Pixel_Sizes(r->ft_face_fallback, 0, size);
      free(fb_path);
    }
  }

  // Load Nerd Font symbols fallback
  if (!r->ft_face_symbols) {
    // Try common Nerd Font names
    char *sym_path = find_font_path("Symbols Nerd Font");
    if (!sym_path)
      sym_path = find_font_path("Symbols Nerd Font Mono");
    if (!sym_path)
      sym_path = find_font_path("NotoSansM Nerd Font");
    if (!sym_path)
      sym_path = find_font_path("NotoSans Nerd Font");
    if (!sym_path)
      sym_path = find_font_path("JetBrainsMono Nerd Font");
    if (!sym_path)
      sym_path = find_font_path("Hack Nerd Font");
    if (!sym_path)
      sym_path = find_font_path("FiraCode Nerd Font");
    if (sym_path) {
      FT_New_Face(r->ft_lib, sym_path, 0, &r->ft_face_symbols);
      FT_Set_Pixel_Sizes(r->ft_face_symbols, 0, size);
      free(sym_path);
    }
  }

  return 0;
}

static uint32_t utf8_next(const char **ptr) {
  const uint8_t *s = (const uint8_t *)*ptr;
  if (!*s)
    return 0;

  uint32_t codepoint = 0;
  int bytes = 0;

  if (*s < 0x80) {
    codepoint = *s;
    bytes = 1;
  } else if ((*s & 0xE0) == 0xC0) {
    codepoint = *s & 0x1F;
    bytes = 2;
  } else if ((*s & 0xF0) == 0xE0) {
    codepoint = *s & 0x0F;
    bytes = 3;
  } else if ((*s & 0xF8) == 0xF0) {
    codepoint = *s & 0x07;
    bytes = 4;
  } else {
    *ptr += 1;
    return 0xFFFD;
  }

  *ptr += 1;
  for (int i = 1; i < bytes; i++) {
    if ((*(*ptr) & 0xC0) != 0x80) {
      return 0xFFFD;
    }
    codepoint = (codepoint << 6) | (*(*ptr)++ & 0x3F);
  }

  return codepoint;
}

int render_text(ZbarRender *r, int x, int y, const char *text, uint32_t color) {
  if (!r->ft_face || !text)
    return 0;

  int pen_x = x;
  int pen_y = y;

  pixman_image_t *src_img = pixman_image_create_solid_fill(
      &(pixman_color_t){.alpha = ((color >> 24) & 0xFF) * 257,
                        .red = ((color >> 16) & 0xFF) * 257,
                        .green = ((color >> 8) & 0xFF) * 257,
                        .blue = (color & 0xFF) * 257});

  const char *p = text;
  while (*p) {
    uint32_t cp = utf8_next(&p);
    if (cp == 0)
      break;

    // Check cache first
    GlyphCacheEntry *cached = glyph_cache_lookup(r, cp);
    if (cached) {
      // Use cached glyph
      if (cached->glyph_img) {
        if (cached->is_color) {
          pixman_image_composite(
              PIXMAN_OP_OVER, cached->glyph_img, NULL, r->image, 0, 0, 0, 0,
              pen_x + cached->bitmap_left, pen_y - cached->bitmap_top,
              cached->width, cached->height);
        } else {
          pixman_image_composite(
              PIXMAN_OP_OVER, src_img, cached->glyph_img, r->image, 0, 0, 0, 0,
              pen_x + cached->bitmap_left, pen_y - cached->bitmap_top,
              cached->width, cached->height);
        }
      }
      pen_x += cached->advance;
      continue;
    }

    // Cache miss - load glyph from font
    FT_Face active_face = r->ft_face;
    bool glyph_loaded = false;
    bool is_color = false;

    if (!FT_Load_Char(r->ft_face, cp, FT_LOAD_RENDER)) {
      glyph_loaded = true;
    } else if (r->ft_face_symbols &&
               !FT_Load_Char(r->ft_face_symbols, cp, FT_LOAD_RENDER)) {
      active_face = r->ft_face_symbols;
      glyph_loaded = true;
    } else if (r->ft_face_fallback &&
               !FT_Load_Char(r->ft_face_fallback, cp,
                             FT_LOAD_RENDER | FT_LOAD_COLOR)) {
      active_face = r->ft_face_fallback;
      glyph_loaded = true;
      is_color = true;
    }

    if (!glyph_loaded)
      continue;

    FT_GlyphSlot g = active_face->glyph;
    int gw = g->bitmap.width;
    int gh = g->bitmap.rows;
    int bitmap_left = g->bitmap_left;
    int bitmap_top = g->bitmap_top;
    int advance = g->advance.x >> 6;

    pixman_image_t *glyph_img = NULL;

    if (gw > 0 && gh > 0) {
      if (g->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY) {
        int aligned_stride = (gw + 3) & ~3;
        uint8_t *aligned_buf = calloc(gh, aligned_stride);
        if (aligned_buf) {
          for (int r_idx = 0; r_idx < gh; r_idx++) {
            memcpy(aligned_buf + r_idx * aligned_stride,
                   g->bitmap.buffer + r_idx * g->bitmap.pitch, gw);
          }
          glyph_img = pixman_image_create_bits(
              PIXMAN_a8, gw, gh, (uint32_t *)aligned_buf, aligned_stride);
          // pixman does not take ownership of the buffer; free it when the
          // cached image is destroyed (eviction or renderer teardown).
          if (glyph_img)
            pixman_image_set_destroy_function(glyph_img,
                                              glyph_buffer_destroy, aligned_buf);
          else
            free(aligned_buf);
          // Composite now
          pixman_image_composite(PIXMAN_OP_OVER, src_img, glyph_img, r->image,
                                 0, 0, 0, 0, pen_x + bitmap_left,
                                 pen_y - bitmap_top, gw, gh);

          // Cache the glyph (image owns buffer now)
          glyph_cache_insert(r, cp, glyph_img, gw, gh, bitmap_left, bitmap_top,
                             advance, false);
        }
      } else if (g->bitmap.pixel_mode == FT_PIXEL_MODE_BGRA) {
        int src_pitch = g->bitmap.pitch;
        int dst_stride = (gw * 4 + 3) & ~3;
        uint8_t *color_buf = calloc(gh, dst_stride);
        if (color_buf) {
          for (int r_idx = 0; r_idx < gh; r_idx++) {
            memcpy(color_buf + r_idx * dst_stride,
                   g->bitmap.buffer + r_idx * src_pitch, gw * 4);
          }
          glyph_img = pixman_image_create_bits(
              PIXMAN_a8r8g8b8, gw, gh, (uint32_t *)color_buf, dst_stride);
          if (glyph_img)
            pixman_image_set_destroy_function(glyph_img,
                                              glyph_buffer_destroy, color_buf);
          else
            free(color_buf);

          pixman_image_composite(PIXMAN_OP_OVER, glyph_img, NULL, r->image, 0,
                                 0, 0, 0, pen_x + bitmap_left,
                                 pen_y - bitmap_top, gw, gh);

          glyph_cache_insert(r, cp, glyph_img, gw, gh, bitmap_left, bitmap_top,
                             advance, true);
        }
      }
    } else {
      // Empty glyph (like space) - cache just the advance
      glyph_cache_insert(r, cp, NULL, 0, 0, 0, 0, advance, false);
    }

    pen_x += advance;
  }

  pixman_image_unref(src_img);
  return pen_x - x;
}

int render_text_width(ZbarRender *r, const char *text) {
  if (!r->ft_face || !text)
    return 0;

  int width = 0;
  const char *p = text;
  while (*p) {
    uint32_t cp = utf8_next(&p);
    if (cp == 0)
      break;

    int adv = 0;
    if (FT_Load_Char(r->ft_face, cp, FT_LOAD_DEFAULT)) {
      if (r->ft_face_fallback &&
          !FT_Load_Char(r->ft_face_fallback, cp, FT_LOAD_DEFAULT)) {
        adv = r->ft_face_fallback->glyph->advance.x >> 6;
      }
    } else {
      adv = r->ft_face->glyph->advance.x >> 6;
    }
    width += adv;
  }
  return width;
}

// --- Dirty Rect Management ---

void render_mark_dirty(ZbarRender *r, int x, int y, int w, int h) {
  if (r->full_redraw)
    return; // Already doing full redraw

  if (r->dirty_rect_count >= MAX_DIRTY_RECTS) {
    // Too many rects, switch to full redraw
    r->full_redraw = true;
    return;
  }

  // Try to merge with existing rect
  for (int i = 0; i < r->dirty_rect_count; i++) {
    DirtyRect *d = &r->dirty_rects[i];
    if (!d->valid)
      continue;

    // Check for intersection/adjacency
    int d_right = d->x + d->width;
    int d_bottom = d->y + d->height;
    int new_right = x + w;
    int new_bottom = y + h;

    if (x <= d_right + 5 && new_right >= d->x - 5 && y <= d_bottom + 5 &&
        new_bottom >= d->y - 5) {
      // Merge: expand existing rect
      int min_x = (x < d->x) ? x : d->x;
      int min_y = (y < d->y) ? y : d->y;
      int max_x = (new_right > d_right) ? new_right : d_right;
      int max_y = (new_bottom > d_bottom) ? new_bottom : d_bottom;
      d->x = min_x;
      d->y = min_y;
      d->width = max_x - min_x;
      d->height = max_y - min_y;
      return;
    }
  }

  // Add new rect
  r->dirty_rects[r->dirty_rect_count].x = x;
  r->dirty_rects[r->dirty_rect_count].y = y;
  r->dirty_rects[r->dirty_rect_count].width = w;
  r->dirty_rects[r->dirty_rect_count].height = h;
  r->dirty_rects[r->dirty_rect_count].valid = true;
  r->dirty_rect_count++;
}

void render_mark_full_redraw(ZbarRender *r) {
  r->full_redraw = true;
  r->dirty_rect_count = 0;
}

void render_clear_dirty(ZbarRender *r) {
  r->full_redraw = false;
  r->dirty_rect_count = 0;
  for (int i = 0; i < MAX_DIRTY_RECTS; i++) {
    r->dirty_rects[i].valid = false;
  }
}

bool render_is_dirty(ZbarRender *r, int x, int y, int w, int h) {
  if (r->full_redraw)
    return true;
  if (r->dirty_rect_count == 0)
    return false;

  int right = x + w;
  int bottom = y + h;

  for (int i = 0; i < r->dirty_rect_count; i++) {
    DirtyRect *d = &r->dirty_rects[i];
    if (!d->valid)
      continue;

    int d_right = d->x + d->width;
    int d_bottom = d->y + d->height;

    // Check intersection
    if (x < d_right && right > d->x && y < d_bottom && bottom > d->y) {
      return true;
    }
  }
  return false;
}

int render_get_dirty_bounds(ZbarRender *r, int *x, int *y, int *w, int *h) {
  if (r->full_redraw) {
    *x = 0;
    *y = 0;
    *w = r->width;
    *h = r->height;
    return 1;
  }

  if (r->dirty_rect_count == 0) {
    return 0;
  }

  // Calculate bounding box of all dirty rects
  int min_x = r->width, min_y = r->height;
  int max_x = 0, max_y = 0;

  for (int i = 0; i < r->dirty_rect_count; i++) {
    DirtyRect *d = &r->dirty_rects[i];
    if (!d->valid)
      continue;

    if (d->x < min_x)
      min_x = d->x;
    if (d->y < min_y)
      min_y = d->y;
    if (d->x + d->width > max_x)
      max_x = d->x + d->width;
    if (d->y + d->height > max_y)
      max_y = d->y + d->height;
  }

  *x = min_x;
  *y = min_y;
  *w = max_x - min_x;
  *h = max_y - min_y;
  return r->dirty_rect_count;
}
