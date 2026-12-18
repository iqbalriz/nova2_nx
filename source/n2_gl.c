/* n2_gl.c -- the GL calls this port changes on their way to the driver.
 *
 *   glCompressedTexImage2D,   the player's data is the set Gameloft's installer
 *   glCompressedTexSubImage2D fetched for an Adreno phone: its textures are
 *                             AMD ATC (ATC_RGB 0x8C92, ATC_RGBA_EXPLICIT_ALPHA
 *                             0x8C93; ATC_RGBA_INTERPOLATED_ALPHA 0x87EE in
 *                             the engine's list). No Switch driver takes ATC.
 *                             Its blocks are S3TC's with another colour
 *                             palette, so each one is rewritten as a DXT1 /
 *                             DXT3 / DXT5 block of the same size ([graphics]
 *                             atc_textures = dxt, when the driver lists the
 *                             S3TC formats), or the image is decoded to RGBA8
 *                             (rgba, 4 to 8 times the memory). S3TC itself
 *                             goes through, or is decoded when the driver
 *                             lacks it.
 *   glGetString               GL_EXTENSIONS gets GL_AMD_compressed_ATC_texture
 *                             added, so the engine keeps to the ATC files it
 *                             has; the strings are logged once.
 *   glTexImage2D,             GL_BGRA_EXT pictures swapped to RGBA (as in
 *   glTexSubImage2D           gangstarrio_nx: Mesa refuses BGRA)
 *   glMatrixMode,             OpenGL ES 1 calls the engine still makes in its
 *   glLoadIdentity,           OpenGL ES 2 context: nothing there to change,
 *   glShadeModel              so they do nothing
 *
 * The window is the size the game is told the screen has, so its viewports
 * need no change. The runtime calls port_gl_wrap for every gl function the
 * engine looks up; whatever is not changed here goes to n2_gltrace.c
 * ([debug] gl_trace). MIT.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "config.h"
#include "dcr_config.h"
#include "gl_layer.h"
#include "n2.h"
#include "util.h"

#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_EXTENSIONS 0x1F03
#define GL_BGRA_EXT 0x80E1
#define GL_COMPRESSED_RGB_S3TC_DXT1 0x83F0
#define GL_COMPRESSED_RGBA_S3TC_DXT1 0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3 0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5 0x83F3
#define GL_ATC_RGB_AMD 0x8C92
#define GL_ATC_RGBA_EXPLICIT_ALPHA_AMD 0x8C93
#define GL_ATC_RGBA_INTERPOLATED_ALPHA_AMD 0x87EE

typedef void (*CTI2DFn)(unsigned, int, unsigned, int, int, int, int, const void *);
typedef void (*CTSI2DFn)(unsigned, int, int, int, int, int, unsigned, int, const void *);
typedef void (*TI2DFn)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
typedef void (*TSI2DFn)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
typedef void (*PixelStoreiFn)(unsigned, int);
typedef const unsigned char *(*GetStringFn)(unsigned);

static CTI2DFn real_cti2d;
static CTSI2DFn real_ctsi2d;
static TI2DFn real_ti2d, real_ti2d_plain;
static TSI2DFn real_tsi2d, real_tsi2d_plain;
static PixelStoreiFn real_pixelstorei;
static GetStringFn real_getstring;

static void note_combo(const char *what, unsigned a, unsigned b, unsigned c);

/* GL work from a thread other than the one holding the context goes nowhere
 * (Mesa drops it, glGetError included): counted and logged once per call */
static Thread *g_gl_thread;
static void note_thread(const char *what) {
  static unsigned long off;
  Thread *t = threadGetSelf();
  if (!g_gl_thread)
    g_gl_thread = t;
  if (t != g_gl_thread && off++ < 8)
    debugPrintf("[gl] %s from another thread (%p, GL thread %p)\n", what, (void *)t, (void *)g_gl_thread);
}

static int g_win_w, g_win_h;
static unsigned long g_decoded[8], g_passed, g_failed, g_bgra;

void n2_gl_set_window(int w, int h) {
  g_win_w = w;
  g_win_h = h;
}

/* ------------------------------------------------------------ colour blocks */
static void rgb565(uint16_t c, uint8_t *o) {
  const unsigned r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
  o[0] = (uint8_t)((r << 3) | (r >> 2));
  o[1] = (uint8_t)((g << 2) | (g >> 4));
  o[2] = (uint8_t)((b << 3) | (b >> 2));
  o[3] = 255;
}

/* S3TC's colour half (8 bytes) -> 16 RGBA texels; dxt1: the three-colour
 * mode with transparent black when c0 <= c1 */
static void s3tc_color(const uint8_t *b, uint8_t out[16][4], int dxt1) {
  const uint16_t c0 = (uint16_t)(b[0] | (b[1] << 8)), c1 = (uint16_t)(b[2] | (b[3] << 8));
  uint8_t pal[4][4];
  rgb565(c0, pal[0]);
  rgb565(c1, pal[1]);
  if (!dxt1 || c0 > c1) {
    for (int k = 0; k < 3; k++) {
      pal[2][k] = (uint8_t)((2 * pal[0][k] + pal[1][k]) / 3);
      pal[3][k] = (uint8_t)((pal[0][k] + 2 * pal[1][k]) / 3);
    }
    pal[2][3] = pal[3][3] = 255;
  } else {
    for (int k = 0; k < 3; k++)
      pal[2][k] = (uint8_t)((pal[0][k] + pal[1][k]) / 2);
    pal[2][3] = 255;
    pal[3][0] = pal[3][1] = pal[3][2] = pal[3][3] = 0;
  }
  const uint32_t idx = (uint32_t)b[4] | ((uint32_t)b[5] << 8) | ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24);
  for (int i = 0; i < 16; i++)
    memcpy(out[i], pal[(idx >> (2 * i)) & 3], 4);
}

/* ATC's colour half (8 bytes). color0 is RGB555 with its top bit choosing the
 * mode, color1 RGB565 (red high, blue low, as S3TC).
 *   mode 0: c0, 5/8 c0 + 3/8 c1, 3/8 c0 + 5/8 c1, c1
 *   mode 1: black, c0 - c1/4, c0, c1 */
static void atc_color(const uint8_t *b, uint8_t out[16][4]) {
  const unsigned c0 = (unsigned)(b[0] | (b[1] << 8)), c1 = (unsigned)(b[2] | (b[3] << 8));
  uint8_t pal[4][4];
  const unsigned r0 = (c0 >> 10) & 31, g0 = (c0 >> 5) & 31, b0 = c0 & 31;
  uint8_t col0[3] = {(uint8_t)((r0 << 3) | (r0 >> 2)), (uint8_t)((g0 << 3) | (g0 >> 2)),
                     (uint8_t)((b0 << 3) | (b0 >> 2))};
  uint8_t col1[4];
  rgb565((uint16_t)c1, col1);
  if (!(c0 & 0x8000)) {
    for (int k = 0; k < 3; k++) {
      pal[0][k] = col0[k];
      pal[1][k] = (uint8_t)((5 * col0[k] + 3 * col1[k]) / 8);
      pal[2][k] = (uint8_t)((3 * col0[k] + 5 * col1[k]) / 8);
      pal[3][k] = col1[k];
    }
  } else {
    for (int k = 0; k < 3; k++) {
      const int d = (int)col0[k] - (int)col1[k] / 4;
      pal[0][k] = 0;
      pal[1][k] = (uint8_t)(d < 0 ? 0 : d);
      pal[2][k] = col0[k];
      pal[3][k] = col1[k];
    }
  }
  pal[0][3] = pal[1][3] = pal[2][3] = pal[3][3] = 255;
  const uint32_t idx = (uint32_t)b[4] | ((uint32_t)b[5] << 8) | ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24);
  for (int i = 0; i < 16; i++)
    memcpy(out[i], pal[(idx >> (2 * i)) & 3], 4);
}

/* 4-bit explicit alpha (S3TC DXT3's, ATC explicit's) */
static void alpha_explicit(const uint8_t *b, uint8_t out[16][4]) {
  for (int i = 0; i < 16; i++) {
    const unsigned a = (b[i / 2] >> ((i & 1) * 4)) & 15;
    out[i][3] = (uint8_t)(a * 17);
  }
}

/* interpolated alpha (S3TC DXT5's, ATC interpolated's) */
static void alpha_interp(const uint8_t *b, uint8_t out[16][4]) {
  const unsigned a0 = b[0], a1 = b[1];
  uint8_t pal[8];
  pal[0] = (uint8_t)a0, pal[1] = (uint8_t)a1;
  if (a0 > a1) {
    for (int k = 1; k < 7; k++)
      pal[k + 1] = (uint8_t)(((7 - k) * a0 + k * a1) / 7);
  } else {
    for (int k = 1; k < 5; k++)
      pal[k + 1] = (uint8_t)(((5 - k) * a0 + k * a1) / 5);
    pal[6] = 0, pal[7] = 255;
  }
  uint64_t bits = 0;
  for (int k = 0; k < 6; k++)
    bits |= (uint64_t)b[2 + k] << (8 * k);
  for (int i = 0; i < 16; i++)
    out[i][3] = pal[(bits >> (3 * i)) & 7];
}

/* the formats decoded here, and their slot in g_decoded (-1: not ours) */
static int fmt_slot(unsigned fmt) {
  switch (fmt) {
  case GL_COMPRESSED_RGB_S3TC_DXT1: return 0;
  case GL_COMPRESSED_RGBA_S3TC_DXT1: return 1;
  case GL_COMPRESSED_RGBA_S3TC_DXT3: return 2;
  case GL_COMPRESSED_RGBA_S3TC_DXT5: return 3;
  case GL_ATC_RGB_AMD: return 4;
  case GL_ATC_RGBA_EXPLICIT_ALPHA_AMD: return 5;
  case GL_ATC_RGBA_INTERPOLATED_ALPHA_AMD: return 6;
  default: return -1;
  }
}
static const char *const k_fmt_name[] = {"DXT1", "DXT1A", "DXT3", "DXT5", "ATC", "ATCA explicit", "ATCA interpolated"};

/* the whole image, w x h texels (any size: partial edge blocks are clipped) */
static uint8_t *decode(unsigned fmt, int w, int h, const uint8_t *src, size_t size) {
  const int bw = (w + 3) / 4, bh = (h + 3) / 4;
  const size_t bsz = fmt == GL_COMPRESSED_RGB_S3TC_DXT1 || fmt == GL_COMPRESSED_RGBA_S3TC_DXT1 || fmt == GL_ATC_RGB_AMD
                         ? 8 : 16;
  if ((size_t)bw * (size_t)bh * bsz > size)
    return NULL;
  uint8_t *out = malloc((size_t)w * (size_t)h * 4);
  if (!out)
    return NULL;
  uint8_t tex[16][4];
  for (int by = 0; by < bh; by++)
    for (int bx = 0; bx < bw; bx++) {
      const uint8_t *b = src + ((size_t)by * bw + bx) * bsz;
      switch (fmt) {
      case GL_COMPRESSED_RGB_S3TC_DXT1:
        s3tc_color(b, tex, 1);
        for (int i = 0; i < 16; i++)
          tex[i][3] = 255;
        break;
      case GL_COMPRESSED_RGBA_S3TC_DXT1: s3tc_color(b, tex, 1); break;
      case GL_COMPRESSED_RGBA_S3TC_DXT3:
        s3tc_color(b + 8, tex, 0);
        alpha_explicit(b, tex);
        break;
      case GL_COMPRESSED_RGBA_S3TC_DXT5:
        s3tc_color(b + 8, tex, 0);
        alpha_interp(b, tex);
        break;
      case GL_ATC_RGB_AMD: atc_color(b, tex); break;
      case GL_ATC_RGBA_EXPLICIT_ALPHA_AMD:
        atc_color(b + 8, tex);
        alpha_explicit(b, tex);
        break;
      default: /* GL_ATC_RGBA_INTERPOLATED_ALPHA_AMD */
        atc_color(b + 8, tex);
        alpha_interp(b, tex);
        break;
      }
      for (int y = 0; y < 4; y++) {
        const int py = by * 4 + y;
        if (py >= h)
          break;
        for (int x = 0; x < 4; x++) {
          const int px = bx * 4 + x;
          if (px >= w)
            break;
          memcpy(out + ((size_t)py * w + px) * 4, tex[y * 4 + x], 4);
        }
      }
    }
  return out;
}

/* ------------------------------------------------------------ ATC -> S3TC */
/* The S3TC formats the driver takes (from GL_EXTENSIONS, read once): DXT1,
 * DXT3, DXT5 */
static int g_s3tc_checked, g_has_dxt1, g_has_dxt3, g_has_dxt5;

static void s3tc_check(void) {
  if (g_s3tc_checked)
    return;
  GetStringFn gs = real_getstring ? real_getstring : (GetStringFn)dcr_gl_lookup("glGetString");
  if (!gs)
    return;
  g_s3tc_checked = 1;
  const char *e = (const char *)gs(GL_EXTENSIONS);
  if (!e)
    return;
  const int s3tc = strstr(e, "GL_EXT_texture_compression_s3tc") != NULL;
  g_has_dxt1 = s3tc || strstr(e, "GL_EXT_texture_compression_dxt1");
  g_has_dxt3 = s3tc || strstr(e, "GL_ANGLE_texture_compression_dxt3");
  g_has_dxt5 = s3tc || strstr(e, "GL_ANGLE_texture_compression_dxt5");
  debugPrintf("[gl] the driver takes DXT1 %s, DXT3 %s, DXT5 %s\n", g_has_dxt1 ? "yes" : "no",
              g_has_dxt3 ? "yes" : "no", g_has_dxt5 ? "yes" : "no");
}

static uint16_t to565(const uint8_t *c) {
  return (uint16_t)(((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3));
}

static void put_color_block(uint8_t *o, uint16_t c0, uint16_t c1, uint32_t idx) {
  o[0] = (uint8_t)c0, o[1] = (uint8_t)(c0 >> 8);
  o[2] = (uint8_t)c1, o[3] = (uint8_t)(c1 >> 8);
  o[4] = (uint8_t)idx, o[5] = (uint8_t)(idx >> 8), o[6] = (uint8_t)(idx >> 16), o[7] = (uint8_t)(idx >> 24);
}

/* 16 texels -> an S3TC colour block in its four-colour mode (c0 > c1): the
 * two texels furthest apart along the block's main axis (its bounding box's
 * diagonal) are the ends, each texel takes the nearest of the four colours */
static void encode_color(const uint8_t tex[16][4], uint8_t *o) {
  int lo[3] = {255, 255, 255}, hi[3] = {0, 0, 0};
  for (int i = 0; i < 16; i++)
    for (int k = 0; k < 3; k++) {
      if (tex[i][k] < lo[k]) lo[k] = tex[i][k];
      if (tex[i][k] > hi[k]) hi[k] = tex[i][k];
    }
  const int ax[3] = {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
  int imin = 0, imax = 0, pmin = 1 << 30, pmax = -(1 << 30);
  for (int i = 0; i < 16; i++) {
    const int p = tex[i][0] * ax[0] + tex[i][1] * ax[1] + tex[i][2] * ax[2];
    if (p < pmin) pmin = p, imin = i;
    if (p > pmax) pmax = p, imax = i;
  }
  uint16_t c0 = to565(tex[imax]), c1 = to565(tex[imin]);
  if (c0 == c1) {
    put_color_block(o, c0, c1, 0);
    return;
  }
  if (c0 < c1) {
    const uint16_t t = c0;
    c0 = c1, c1 = t;
  }
  uint8_t pal[4][4];
  rgb565(c0, pal[0]);
  rgb565(c1, pal[1]);
  for (int k = 0; k < 3; k++) {
    pal[2][k] = (uint8_t)((2 * pal[0][k] + pal[1][k]) / 3);
    pal[3][k] = (uint8_t)((pal[0][k] + 2 * pal[1][k]) / 3);
  }
  uint32_t idx = 0;
  for (int i = 0; i < 16; i++) {
    int best = 0, bd = 1 << 30;
    for (int j = 0; j < 4; j++) {
      const int dr = tex[i][0] - pal[j][0], dg = tex[i][1] - pal[j][1], db = tex[i][2] - pal[j][2];
      const int d = dr * dr + dg * dg + db * db;
      if (d < bd) bd = d, best = j;
    }
    idx |= (uint32_t)best << (2 * i);
  }
  put_color_block(o, c0, c1, idx);
}

/* An ATC colour block (8 bytes) as an S3TC one. Its first mode is S3TC's
 * four-colour mode with the in-between colours at 3/8 and 5/8 instead of 1/3
 * and 2/3: the same ends and the indices renumbered. Its second mode (black,
 * c0 - c1/4, c0, c1) has no S3TC form: that block is decoded and encoded again. */
static void atc_to_s3tc_color(const uint8_t *b, uint8_t *o) {
  const unsigned raw0 = (unsigned)(b[0] | (b[1] << 8)), raw1 = (unsigned)(b[2] | (b[3] << 8));
  const uint32_t idx = (uint32_t)b[4] | ((uint32_t)b[5] << 8) | ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24);
  if (raw0 & 0x8000) {
    uint8_t tex[16][4];
    atc_color(b, tex);
    encode_color(tex, o);
    return;
  }
  /* RGB555 -> RGB565: green gets its sixth bit from its top bit */
  const unsigned g5 = (raw0 >> 5) & 31;
  const uint16_t c0 = (uint16_t)(((raw0 >> 10) & 31) << 11 | ((g5 << 1) | (g5 >> 4)) << 5 | (raw0 & 31));
  const uint16_t c1 = (uint16_t)raw1;
  if (c0 == c1) {
    put_color_block(o, c0, c1, 0);
    return;
  }
  /* ATC index (c0, near c0, near c1, c1) -> S3TC's (c0, c1, near c0, near c1) */
  static const uint8_t k_fwd[4] = {0, 2, 3, 1}, k_swap[4] = {1, 3, 2, 0};
  const uint8_t *map = c0 > c1 ? k_fwd : k_swap;
  uint32_t out = 0;
  for (int i = 0; i < 16; i++)
    out |= (uint32_t)map[(idx >> (2 * i)) & 3] << (2 * i);
  if (c0 > c1)
    put_color_block(o, c0, c1, out);
  else
    put_color_block(o, c1, c0, out);
}

/* The whole image: ATC_RGB -> DXT1, ATC explicit alpha -> DXT3 (the alpha
 * half is the same), ATC interpolated alpha -> DXT5 (the same too). *out_fmt
 * is the S3TC format; NULL when the driver lacks it or the data is short. */
static uint8_t *atc_to_s3tc(unsigned fmt, int w, int h, const uint8_t *src, size_t size, unsigned *out_fmt,
                            size_t *out_size) {
  s3tc_check();
  unsigned to;
  size_t bsz;
  switch (fmt) {
  case GL_ATC_RGB_AMD:
    if (!g_has_dxt1) return NULL;
    to = GL_COMPRESSED_RGB_S3TC_DXT1, bsz = 8;
    break;
  case GL_ATC_RGBA_EXPLICIT_ALPHA_AMD:
    if (!g_has_dxt3) return NULL;
    to = GL_COMPRESSED_RGBA_S3TC_DXT3, bsz = 16;
    break;
  case GL_ATC_RGBA_INTERPOLATED_ALPHA_AMD:
    if (!g_has_dxt5) return NULL;
    to = GL_COMPRESSED_RGBA_S3TC_DXT5, bsz = 16;
    break;
  default:
    return NULL;
  }
  const size_t blocks = (size_t)((w + 3) / 4) * (size_t)((h + 3) / 4);
  if (blocks * bsz > size)
    return NULL;
  uint8_t *out = malloc(blocks * bsz);
  if (!out)
    return NULL;
  for (size_t i = 0; i < blocks; i++) {
    const uint8_t *b = src + i * bsz;
    uint8_t *o = out + i * bsz;
    if (bsz == 16) {
      memcpy(o, b, 8);
      atc_to_s3tc_color(b + 8, o + 8);
    } else {
      atc_to_s3tc_color(b, o);
    }
  }
  *out_fmt = to;
  *out_size = blocks * bsz;
  return out;
}

static int is_atc(unsigned fmt) {
  return fmt == GL_ATC_RGB_AMD || fmt == GL_ATC_RGBA_EXPLICIT_ALPHA_AMD || fmt == GL_ATC_RGBA_INTERPOLATED_ALPHA_AMD;
}
static int is_s3tc(unsigned fmt) {
  return fmt == GL_COMPRESSED_RGB_S3TC_DXT1 || fmt == GL_COMPRESSED_RGBA_S3TC_DXT1 ||
         fmt == GL_COMPRESSED_RGBA_S3TC_DXT3 || fmt == GL_COMPRESSED_RGBA_S3TC_DXT5;
}
/* S3TC the driver takes as it is */
static int s3tc_native(unsigned fmt) {
  s3tc_check();
  return fmt == GL_COMPRESSED_RGBA_S3TC_DXT3   ? g_has_dxt3
         : fmt == GL_COMPRESSED_RGBA_S3TC_DXT5 ? g_has_dxt5
                                               : g_has_dxt1;
}

static unsigned long g_transcoded[3];

typedef void (*TexParameteriFn)(unsigned, unsigned, int);
static TexParameteriFn real_texparameteri;
#define GL_TEXTURE_MAX_LEVEL_APPLE 0x813D

static void lookup_plain(void) {
  if (!real_ti2d_plain) { /* the driver's own, not the wrapper's */
    real_texparameteri = (TexParameteriFn)dcr_gl_lookup("glTexParameteri");
    real_ti2d_plain = (TI2DFn)dcr_gl_lookup("glTexImage2D");
    real_tsi2d_plain = (TSI2DFn)dcr_gl_lookup("glTexSubImage2D");
    real_pixelstorei = (PixelStoreiFn)dcr_gl_lookup("glPixelStorei");
  }
}

/* The engine's compressed mip chains stop where ATC's 4x4 blocks do (or at
 * level 0, with a mipmapped filter): Adreno's driver drew such a texture,
 * Mesa takes it as incomplete and draws the object untextured (white). The
 * chain is ended at the last level given (GL_APPLE_texture_max_level); a
 * later level moves the end on. */
static void end_chain(unsigned target, int level) {
  if (real_texparameteri)
    real_texparameteri(target, GL_TEXTURE_MAX_LEVEL_APPLE, level);
}

static void w_cti2d(unsigned target, int level, unsigned fmt, int w, int h, int border, int size, const void *data) {
  lookup_plain();
  note_thread("glCompressedTexImage2D");
  note_combo("glCompressedTexImage2D", fmt, (unsigned)level, (unsigned)(w <= 4 || h <= 4));
  const int slot = fmt_slot(fmt);
  if (slot < 0 || (is_s3tc(fmt) && s3tc_native(fmt))) {
    if (!g_passed++)
      debugPrintf("[gl] compressed texture format 0x%x (%dx%d) handed to the driver as it is\n", fmt, w, h);
    real_cti2d(target, level, fmt, w, h, border, size, data);
    if (is_s3tc(fmt))
      end_chain(target, level);
    return;
  }
  if (w <= 0 || h <= 0) {
    real_cti2d(target, level, fmt, w, h, border, size, data);
    return;
  }
  /* ATC -> S3TC of the same size */
  if (is_atc(fmt) && !dcr_config()->atc_rgba) {
    unsigned to = 0;
    size_t tsize = 0;
    uint8_t *t = data ? atc_to_s3tc(fmt, w, h, data, (size_t)(size > 0 ? size : 0), &to, &tsize) : NULL;
    if (t) {
      real_cti2d(target, level, to, w, h, border, (int)tsize, t);
      free(t);
      end_chain(target, level);
      const int k = fmt == GL_ATC_RGB_AMD ? 0 : fmt == GL_ATC_RGBA_EXPLICIT_ALPHA_AMD ? 1 : 2;
      if (!g_transcoded[k]++)
        debugPrintf("[gl] first %s texture (0x%x, %dx%d, level %d): rewritten as S3TC 0x%x\n", k_fmt_name[slot], fmt,
                    w, h, level, to);
      return;
    }
  }
  if (real_ti2d_plain) {
    uint8_t *rgba = data ? decode(fmt, w, h, data, (size_t)(size > 0 ? size : 0)) : NULL;
    if (rgba || !data) {
      if (real_pixelstorei)
        real_pixelstorei(GL_UNPACK_ALIGNMENT, 4);
      real_ti2d_plain(target, level, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
      free(rgba);
      end_chain(target, level);
      if (!g_decoded[slot]++)
        debugPrintf("[gl] first %s texture (0x%x, %dx%d, level %d): decoded to RGBA\n", k_fmt_name[slot], fmt, w, h,
                    level);
      return;
    }
  }
  if (g_failed++ < 10)
    debugPrintf("[gl] %s texture %dx%d (%d bytes) could not be converted\n", k_fmt_name[slot], w, h, size);
  real_cti2d(target, level, fmt, w, h, border, size, data);
}

static void w_ctsi2d(unsigned target, int level, int x, int y, int w, int h, unsigned fmt, int size,
                     const void *data) {
  lookup_plain();
  const int slot = fmt_slot(fmt);
  if (slot < 0 || !data || w <= 0 || h <= 0 || (is_s3tc(fmt) && s3tc_native(fmt))) {
    real_ctsi2d(target, level, x, y, w, h, fmt, size, data);
    return;
  }
  if (is_atc(fmt) && !dcr_config()->atc_rgba) {
    unsigned to = 0;
    size_t tsize = 0;
    uint8_t *t = atc_to_s3tc(fmt, w, h, data, (size_t)(size > 0 ? size : 0), &to, &tsize);
    if (t) {
      real_ctsi2d(target, level, x, y, w, h, to, (int)tsize, t);
      free(t);
      return;
    }
  }
  if (real_tsi2d_plain) {
    uint8_t *rgba = decode(fmt, w, h, data, (size_t)(size > 0 ? size : 0));
    if (rgba) {
      if (real_pixelstorei)
        real_pixelstorei(GL_UNPACK_ALIGNMENT, 4);
      real_tsi2d_plain(target, level, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
      free(rgba);
      return;
    }
  }
  real_ctsi2d(target, level, x, y, w, h, fmt, size, data);
}

/* ------------------------------------------------------------ BGRA */
static uint8_t *bgra_to_rgba(const void *data, int w, int h) {
  uint8_t *t = malloc((size_t)w * (size_t)h * 4);
  if (!t)
    return NULL;
  const uint8_t *s = data;
  for (size_t i = 0, n = (size_t)w * (size_t)h; i < n; i++) {
    t[i * 4 + 0] = s[i * 4 + 2];
    t[i * 4 + 1] = s[i * 4 + 1];
    t[i * 4 + 2] = s[i * 4 + 0];
    t[i * 4 + 3] = s[i * 4 + 3];
  }
  return t;
}

/* each new (call, a, b, c) combination once, with [debug] gl_trace */
static void note_combo(const char *what, unsigned a, unsigned b, unsigned c) {
  static uint32_t seen[96];
  static int n;
  if (!dcr_config()->gl_trace)
    return;
  const uint32_t key = (uint32_t)what[0] * 2654435761u ^ a * 40503u ^ b * 977u ^ c;
  for (int i = 0; i < n; i++)
    if (seen[i] == key)
      return;
  if (n < 96)
    seen[n++] = key;
  debugPrintf("[gl] %s 0x%x 0x%x 0x%x\n", what, a, b, c);
}

typedef void (*TexEnviFn)(unsigned, unsigned, int);
typedef void (*TexEnvfFn)(unsigned, unsigned, float);
static TexEnviFn real_texenvi;
static TexEnvfFn real_texenvf;
static void w_texenvi(unsigned t, unsigned p, int v) {
  note_combo("glTexEnvi", t, p, (unsigned)v);
  real_texenvi(t, p, v);
}
static void w_texenvf(unsigned t, unsigned p, float v) {
  note_combo("glTexEnvf", t, p, (unsigned)v);
  real_texenvf(t, p, v);
}

static void w_ti2d(unsigned target, int level, int ifmt, int w, int h, int border, unsigned fmt, unsigned type,
                   const void *data) {
  note_thread("glTexImage2D");
  note_combo("glTexImage2D", (unsigned)ifmt, fmt, type);
  uint8_t *tmp = NULL;
  if (fmt == GL_BGRA_EXT && type == GL_UNSIGNED_BYTE) {
    if (data)
      data = tmp = bgra_to_rgba(data, w, h);
    fmt = GL_RGBA;
    ifmt = GL_RGBA;
    if (!g_bgra++)
      debugPrintf("[gl] first BGRA texture (%dx%d): swapped to RGBA\n", w, h);
  } else if ((unsigned)ifmt == GL_BGRA_EXT) {
    ifmt = GL_RGBA;
  }
  real_ti2d(target, level, ifmt, w, h, border, fmt, type, data);
  free(tmp);
}

static void w_tsi2d(unsigned target, int level, int x, int y, int w, int h, unsigned fmt, unsigned type,
                    const void *data) {
  uint8_t *tmp = NULL;
  if (fmt == GL_BGRA_EXT && type == GL_UNSIGNED_BYTE) {
    if (data)
      data = tmp = bgra_to_rgba(data, w, h);
    fmt = GL_RGBA;
  }
  real_tsi2d(target, level, x, y, w, h, fmt, type, data);
  free(tmp);
}

/* ------------------------------------------------------------ strings */
static const unsigned char *w_getstring(unsigned name) {
  const unsigned char *s = real_getstring(name);
  if (name == GL_EXTENSIONS && s) {
    static char *ext;
    if (!ext) {
      const size_t n = strlen((const char *)s);
      ext = malloc(n + 64);
      /* first: Glitch reads the list into a buffer of its own, and Mesa's
       * (about 3 KB) does not fit; what comes first is what it sees */
      if (ext)
        snprintf(ext, n + 64, "GL_AMD_compressed_ATC_texture %s", (const char *)s);
      debugPrintf("[gl] GL_EXTENSIONS: %u bytes, GL_AMD_compressed_ATC_texture put first\n", (unsigned)n);
    }
    if (ext)
      s = (const unsigned char *)ext;
  }
  static unsigned told;
  if (name >= 0x1F00 && name <= 0x1F03 && !(told & (1u << (name - 0x1F00)))) {
    told |= 1u << (name - 0x1F00);
    static const char *const k_what[] = {"vendor", "renderer", "version", "extensions"};
    debugPrintf("[gl] %s: %.1500s\n", k_what[name - 0x1F00], s ? (const char *)s : "(null)");
  }
  return s;
}

/* glShaderSource: the engine's shaders were written for the phones' drivers,
 * which let some slips through that Mesa's preprocessor refuses:
 * UnlitTexturedFP.glsl has "#endif]" (the words after #endif / #else are
 * dropped: they mean nothing to the preprocessor), and the skinned materials
 * put "&#x0A;" after a #define (made a line break). */
typedef void (*ShaderSourceFn)(unsigned, int, const char *const *, const int *);
static ShaderSourceFn real_shadersource;
static void w_shadersource(unsigned sh, int count, const char *const *str, const int *len) {
  size_t total = 0;
  for (int i = 0; i < count; i++)
    total += str[i] ? (len && len[i] >= 0 ? (size_t)len[i] : strlen(str[i])) : 0;
  char *src = malloc(total + 1);
  if (!src) {
    real_shadersource(sh, count, str, len);
    return;
  }
  size_t o = 0;
  for (int i = 0; i < count; i++) {
    if (!str[i])
      continue;
    const size_t n = len && len[i] >= 0 ? (size_t)len[i] : strlen(str[i]);
    memcpy(src + o, str[i], n);
    o += n;
  }
  src[o] = 0;
  int fixed = 0;
  /* a material's defines, taken from its XML with the line break still
   * written as an entity ("#define TEXTURED&#x0A;"): the entity is the
   * line break (same length: spaces after it) */
  for (char *e = strstr(src, "&#x0A;"); e; e = strstr(e, "&#x0A;")) {
    memcpy(e, "\n     ", 6);
    fixed++;
  }
  for (char *line = src; line && *line;) {
    char *eol = strchr(line, '\n');
    char *p = line;
    while (*p == ' ' || *p == '\t')
      p++;
    if (*p == '#') {
      p++;
      while (*p == ' ' || *p == '\t')
        p++;
      int w = !strncmp(p, "endif", 5) ? 5 : !strncmp(p, "else", 4) ? 4 : 0;
      if (w) {
        char *q = p + w, *end = eol ? eol : p + strlen(p);
        char *r = q;
        while (r < end && (*r == ' ' || *r == '\t' || *r == '\r'))
          r++;
        if (r < end && !(r[0] == '/' && r + 1 < end && (r[1] == '/' || r[1] == '*'))) {
          for (char *k = q; k < end; k++)
            *k = ' ';
          fixed++;
        }
      }
    }
    line = eol ? eol + 1 : NULL;
  }
  static unsigned told;
  if (fixed && told++ < 4)
    debugPrintf("[gl] shader %u: %d fix(es) for Mesa (stray words after #endif / #else, \"&#x0A;\")\n", sh, fixed);
  const char *one = src;
  real_shadersource(sh, 1, &one, NULL);
  free(src);
}

/* glCompileShader: a shader Mesa refuses is logged with its source (the
 * engine logs only the error), the first 8 of them. */
typedef void (*CompileShaderFn)(unsigned);
typedef void (*GetShaderivFn)(unsigned, unsigned, int *);
typedef void (*GetShaderSourceFn)(unsigned, int, int *, char *);
static CompileShaderFn real_compileshader;
static void w_compileshader(unsigned sh) {
  real_compileshader(sh);
  static int told;
  static GetShaderivFn getiv;
  static GetShaderSourceFn getsrc;
  if (told >= 8)
    return;
  if (!getiv) {
    getiv = (GetShaderivFn)dcr_gl_lookup("glGetShaderiv");
    getsrc = (GetShaderSourceFn)dcr_gl_lookup("glGetShaderSource");
  }
  if (!getiv || !getsrc)
    return;
  int ok = 1, len = 0;
  getiv(sh, 0x8B81 /*COMPILE_STATUS*/, &ok);
  if (ok)
    return;
  told++;
  {
    typedef void (*GetShaderInfoLogFn)(unsigned, int, int *, char *);
    static GetShaderInfoLogFn getlog;
    if (!getlog)
      getlog = (GetShaderInfoLogFn)dcr_gl_lookup("glGetShaderInfoLog");
    char msg[512] = "";
    if (getlog)
      getlog(sh, sizeof msg, NULL, msg);
    debugPrintf("[gl] shader %u: Mesa says: %s\n", sh, msg);
  }
  getiv(sh, 0x8B88 /*SHADER_SOURCE_LENGTH*/, &len);
  char *src = len > 0 ? malloc((size_t)len + 1) : NULL;
  if (!src)
    return;
  getsrc(sh, len + 1, NULL, src);
  src[len] = 0;
  debugPrintf("[gl] shader %u did not compile; its source (%d bytes):\n", sh, len);
  int line = 1;
  for (char *p = src; *p;) {
    char *e = strchr(p, '\n');
    if (e)
      *e = 0;
    if (line <= (told <= 2 ? 400 : 60))
      debugPrintf("[gl] %3d| %s\n", line, p);
    line++;
    if (!e)
      break;
    p = e + 1;
  }
  free(src);
  log_flush_ring();
}

/* CALLBACK (gl_layer.h): a gl* function the engine looked up. */
static void w_matrixmode(unsigned mode) {
  static int told;
  if (!told++)
    debugPrintf("[gl] glMatrixMode(0x%x) in the ES 2 context: ignored\n", mode);
}
static void w_noarg(void) {}
static void w_shademodel(unsigned mode) { (void)mode; }

uintptr_t port_gl_wrap(const char *name, uintptr_t real) {
  if (!name)
    return 0;
  if (!strcmp(name, "glMatrixMode"))
    return (uintptr_t)w_matrixmode;
  if (!strcmp(name, "glLoadIdentity"))
    return (uintptr_t)w_noarg;
  if (!strcmp(name, "glShadeModel"))
    return (uintptr_t)w_shademodel;
  if (!real)
    return 0;
  if (!strcmp(name, "glCompressedTexImage2D")) {
    real_cti2d = (CTI2DFn)real;
    return (uintptr_t)w_cti2d;
  }
  if (!strcmp(name, "glCompressedTexSubImage2D")) {
    real_ctsi2d = (CTSI2DFn)real;
    return (uintptr_t)w_ctsi2d;
  }
  if (!strcmp(name, "glTexEnvi")) {
    real_texenvi = (TexEnviFn)real;
    return (uintptr_t)w_texenvi;
  }
  if (!strcmp(name, "glTexEnvf")) {
    real_texenvf = (TexEnvfFn)real;
    return (uintptr_t)w_texenvf;
  }
  if (!strcmp(name, "glTexImage2D")) {
    real_ti2d = (TI2DFn)real;
    return (uintptr_t)w_ti2d;
  }
  if (!strcmp(name, "glTexSubImage2D")) {
    real_tsi2d = (TSI2DFn)real;
    return (uintptr_t)w_tsi2d;
  }
  if (!strcmp(name, "glShaderSource")) {
    real_shadersource = (ShaderSourceFn)real;
    return (uintptr_t)w_shadersource;
  }
  if (!strcmp(name, "glCompileShader")) {
    real_compileshader = (CompileShaderFn)real;
    return (uintptr_t)w_compileshader;
  }
  if (!strcmp(name, "glGetString")) {
    real_getstring = (GetStringFn)real;
    return (uintptr_t)w_getstring;
  }
  return n2_gltrace_wrap(name, real);
}

void n2_gl_report(void) {
  static int told;
  if (told++)
    return;
  char line[256];
  int o = 0;
  for (int i = 0; i < 7; i++)
    o += snprintf(line + o, sizeof line - (size_t)o, "%s%s %lu", i ? ", " : "", k_fmt_name[i], g_decoded[i]);
  debugPrintf("[gl] textures rewritten as S3TC: ATC %lu, ATCA explicit %lu, ATCA interpolated %lu; decoded: %s; "
              "BGRA %lu; failed %lu; passed through %lu\n",
              g_transcoded[0], g_transcoded[1], g_transcoded[2], line, g_bgra, g_failed, g_passed);
}
