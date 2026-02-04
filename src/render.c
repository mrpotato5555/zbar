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

void render_destroy(ZbarRender *r) {
  if (!r)
    return;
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

static char *find_font_path(const char *name) {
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

    // Try to load glyph from primary face
    FT_Face active_face = r->ft_face;
    bool glyph_loaded = false;

    if (!FT_Load_Char(r->ft_face, cp, FT_LOAD_RENDER)) {
      glyph_loaded = true;
    } else if (r->ft_face_symbols &&
               !FT_Load_Char(r->ft_face_symbols, cp, FT_LOAD_RENDER)) {
      // Try Nerd Font symbols fallback
      active_face = r->ft_face_symbols;
      glyph_loaded = true;
    } else if (r->ft_face_fallback &&
               !FT_Load_Char(r->ft_face_fallback, cp,
                             FT_LOAD_RENDER | FT_LOAD_COLOR)) {
      // Try emoji fallback
      active_face = r->ft_face_fallback;
      glyph_loaded = true;
    }

    if (!glyph_loaded)
      continue;

    FT_GlyphSlot g = active_face->glyph;

    int gw = g->bitmap.width;
    int gh = g->bitmap.rows;
    int bitmap_left = g->bitmap_left;
    int bitmap_top = g->bitmap_top;

    if (gw > 0 && gh > 0) {
      int aligned_stride = (gw + 3) & ~3;
      uint8_t *aligned_buf = calloc(gh, aligned_stride);
      if (!aligned_buf)
        continue;

      if (g->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY) {
        for (int r_idx = 0; r_idx < gh; r_idx++) {
          memcpy(aligned_buf + r_idx * aligned_stride,
                 g->bitmap.buffer + r_idx * g->bitmap.pitch, gw);
        }

        pixman_image_t *mask = pixman_image_create_bits(
            PIXMAN_a8, gw, gh, (uint32_t *)aligned_buf, aligned_stride);

        pixman_image_composite(PIXMAN_OP_OVER, src_img, mask, r->image, 0, 0, 0,
                               0, pen_x + bitmap_left, pen_y - bitmap_top, gw,
                               gh);
        pixman_image_unref(mask);

      } else if (g->bitmap.pixel_mode == FT_PIXEL_MODE_BGRA) {
        int src_pitch = g->bitmap.pitch;
        int dst_stride = (gw * 4 + 3) & ~3;
        uint8_t *color_buf = calloc(gh, dst_stride);

        if (color_buf) {
          for (int r_idx = 0; r_idx < gh; r_idx++) {
            memcpy(color_buf + r_idx * dst_stride,
                   g->bitmap.buffer + r_idx * src_pitch, gw * 4);
          }

          pixman_image_t *glyph_img = pixman_image_create_bits(
              PIXMAN_a8r8g8b8, gw, gh, (uint32_t *)color_buf, dst_stride);

          pixman_image_composite(PIXMAN_OP_OVER, glyph_img, NULL, r->image, 0,
                                 0, 0, 0, pen_x + bitmap_left,
                                 pen_y - bitmap_top, gw, gh);

          pixman_image_unref(glyph_img);
          free(color_buf);
        }
        free(aligned_buf);
      } else {
        free(aligned_buf);
        pen_x += g->advance.x >> 6;
        continue;
      }

      if (g->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY)
        free(aligned_buf);
    }

    pen_x += g->advance.x >> 6;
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
