#include "misc/xmas.h"
#include <math.h>
#include <pthread.h>
#include <string.h>

int g_xmas_style = XMAS_SANTA;
const char* g_xmas_style_names[] = { "santa", "garland", "gingerbread", "candy" };

// ---- shared helpers --------------------------------------------------------

// Unfocused windows can be darkened or greyed: every colour goes
// through here, so the outfits stay opaque at any setting.
struct xmas_tint { float dim, grey; };

static void xmas_rgb(struct xmas_tint t, uint32_t hex, float* r, float* g, float* b) {
  *r = ((hex >> 16) & 255) / 255.f; *g = ((hex >> 8) & 255) / 255.f; *b = (hex & 255) / 255.f;
  float l = .3f * *r + .59f * *g + .11f * *b;
  *r += (l - *r) * t.grey; *g += (l - *g) * t.grey; *b += (l - *b) * t.grey;
  *r *= 1.f - t.dim; *g *= 1.f - t.dim; *b *= 1.f - t.dim;
}

static void xmas_fill(CGContextRef c, struct xmas_tint t, uint32_t hex, float alpha) {
  float r, g, b; xmas_rgb(t, hex, &r, &g, &b);
  CGContextSetRGBFillColor(c, r, g, b, alpha);
}

static void xmas_stroke(CGContextRef c, struct xmas_tint t, uint32_t hex, float alpha) {
  float r, g, b; xmas_rgb(t, hex, &r, &g, &b);
  CGContextSetRGBStrokeColor(c, r, g, b, alpha);
}

// Stable pseudo-random numbers in [0,1): the same window always gets the same
// sprinkles and lights, so redraws never shimmer.
static float xmas_rand(uint32_t seed, uint32_t i) {
  uint32_t h = seed * 0x9e3779b1u ^ i * 0x85ebca6bu;
  h ^= h >> 16; h *= 0x85ebca6bu; h ^= h >> 13; h *= 0xc2b2ae35u; h ^= h >> 16;
  return (h & 0xffffff) / 16777216.f;
}

// A point `s` along the perimeter of a rounded rect, and the outward normal
// there. Runs anticlockwise from the start of the bottom edge.
static float xmas_perimeter(CGRect r, float rad) {
  return 2.f * (r.size.width - 2.f * rad) + 2.f * (r.size.height - 2.f * rad)
         + 2.f * (float)M_PI * rad;
}

static void xmas_walk(CGRect r, float rad, float s, CGPoint* p, CGPoint* n) {
  float x0 = CGRectGetMinX(r), x1 = CGRectGetMaxX(r);
  float y0 = CGRectGetMinY(r), y1 = CGRectGetMaxY(r);
  float w = fmaxf(0.f, r.size.width - 2.f * rad), h = fmaxf(0.f, r.size.height - 2.f * rad);
  float arc = (float)M_PI_2 * rad;
  float P = xmas_perimeter(r, rad);
  s = fmodf(s, P); if (s < 0.f) s += P;
  // straight edge, then arc, four times
  const struct { float sx, sy, dx, dy, nx, ny, cx, cy, a0; } seg[4] = {
    { x0 + rad, y0, 1, 0, 0, -1, x1 - rad, y0 + rad, -(float)M_PI_2 },
    { x1, y0 + rad, 0, 1, 1, 0,  x1 - rad, y1 - rad, 0.f },
    { x1 - rad, y1, -1, 0, 0, 1, x0 + rad, y1 - rad, (float)M_PI_2 },
    { x0, y1 - rad, 0, -1, -1, 0, x0 + rad, y0 + rad, (float)M_PI },
  };
  for (int i = 0; i < 4; i++) {
    float len = (i & 1) ? h : w;
    if (s <= len) {
      *p = CGPointMake(seg[i].sx + seg[i].dx * s, seg[i].sy + seg[i].dy * s);
      *n = CGPointMake(seg[i].nx, seg[i].ny);
      return;
    }
    s -= len;
    if (s <= arc || i == 3) {
      float a = seg[i].a0 + (rad > 0.f ? fminf(s, arc) / rad : 0.f);
      *n = CGPointMake(cosf(a), sinf(a));
      *p = CGPointMake(seg[i].cx + n->x * rad, seg[i].cy + n->y * rad);
      return;
    }
    s -= arc;
  }
}

// Where the middle of each corner's arc is, as a perimeter distance.
static float xmas_corner_at(CGRect r, float rad, int corner /* 0 BR, 1 TR, 2 TL, 3 BL */) {
  float w = fmaxf(0.f, r.size.width - 2.f * rad), h = fmaxf(0.f, r.size.height - 2.f * rad);
  float arc = (float)M_PI_2 * rad;
  float s = 0.f;
  for (int i = 0; i <= corner; i++) s += ((i & 1) ? h : w) + (i < corner ? arc : arc * 0.5f);
  return s;
}

static CGPoint xmas_along(CGPoint p, CGPoint n, float across) {
  return CGPointMake(p.x + n.x * across, p.y + n.y * across);
}

// Clip to the ring between the window (less the tuck that hides under it) and
// the band, grown by `fuzz` so soft outlines are not cut flat.
static void xmas_clip_ring(CGContextRef c, CGRect win, float radius, float band,
                           float tuck, float fuzz) {
  CGRect outer = CGRectInset(win, -band - fuzz, -band - fuzz);
  CGRect inner = CGRectInset(win, tuck, tuck);
  float orad = radius + band + fuzz, irad = fmaxf(0.f, radius - tuck);
  CGMutablePathRef ring = CGPathCreateMutable();
  CGPathAddRoundedRect(ring, NULL, outer, orad, orad);
  CGPathAddRoundedRect(ring, NULL, inner, irad, irad);
  CGContextAddPath(c, ring);
  CGContextEOClip(c);
  CFRelease(ring);
}

static void xmas_dot(CGMutablePathRef p, CGPoint at, float r) {
  CGPathAddEllipseInRect(p, NULL, CGRectMake(at.x - r, at.y - r, 2 * r, 2 * r));
}

// White fur: overlapping tufts, shaded from below, lit from above.
static void xmas_fur(CGContextRef c, struct xmas_tint t, CGMutablePathRef shade,
                     CGMutablePathRef body, CGMutablePathRef light) {
  CGContextSaveGState(c);
  CGContextTranslateCTM(c, 0.4f, -0.7f);
  xmas_fill(c, t, 0xffc9c0b3, 1.f); CGContextAddPath(c, shade); CGContextFillPath(c);
  CGContextRestoreGState(c);
  xmas_fill(c, t, 0xfff4f0e8, 1.f); CGContextAddPath(c, body);  CGContextFillPath(c);
  xmas_fill(c, t, 0xffffffff, 1.f); CGContextAddPath(c, light); CGContextFillPath(c);
}

static void xmas_tuft(CGMutablePathRef shade, CGMutablePathRef body, CGMutablePathRef light,
                      CGPoint at, float r) {
  xmas_dot(shade, at, r);
  xmas_dot(body, at, r * 0.9f);
  xmas_dot(light, CGPointMake(at.x - r * 0.2f, at.y + r * 0.25f), r * 0.45f);
}

// ---- stamps ----------------------------------------------------------------
//
// Fir needles and fur are thousands of tiny shapes: drawn one by one they cost
// hundreds of milliseconds per full-screen redraw. Instead a few sprigs and
// tufts are drawn once, cached, and stamped along the band, rotated to follow
// it, so a redraw is a few hundred small image draws.

enum { XMAS_SPRIG = 0, XMAS_FLUFF };
#define XMAS_VARIANTS 3
#define XMAS_STAMP_CACHE 32

struct xmas_stamp { int kind, variant; float band, dim, grey, scale; CGImageRef img; };
static struct xmas_stamp g_stamps[XMAS_STAMP_CACHE];
static int g_stamp_n = 0;
static pthread_mutex_t g_stamp_lock = PTHREAD_MUTEX_INITIALIZER;

static float xmas_stamp_size(int kind, float band) {
  return band * (kind == XMAS_SPRIG ? 1.6f : 1.5f);
}

static CGImageRef xmas_render_stamp(int kind, int variant, float band,
                                    struct xmas_tint t, float scale) {
  float S = xmas_stamp_size(kind, band);
  int px = (int)ceilf(S * scale);
  CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c = CGBitmapContextCreate(NULL, px, px, 8, 0, cs,
      kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
  CGColorSpaceRelease(cs);
  if (!c) return NULL;
  CGContextScaleCTM(c, scale, scale);
  CGContextTranslateCTM(c, S * 0.5f, S * 0.5f);
  uint32_t seed = 0x5eedu + (uint32_t)variant * 7919u + (uint32_t)kind * 104729u;

  if (kind == XMAS_SPRIG) {
    // needles leaning along +x, the direction the garland runs
    static const uint32_t greens[3] = { 0xff1d5c34, 0xff2f7a45, 0xff4c9a5c };
    CGMutablePathRef needles[3] = { CGPathCreateMutable(), CGPathCreateMutable(), CGPathCreateMutable() };
    for (int k = 0; k < 40; k++) {
      float x = (xmas_rand(seed, k * 4) - 0.5f) * band * 1.0f;
      float y = (xmas_rand(seed, k * 4 + 1) - 0.5f) * band * 0.85f;
      float lean = (xmas_rand(seed, k * 4 + 2) - 0.5f) * 1.9f;
      float len = band * (0.26f + 0.2f * xmas_rand(seed, k * 4 + 3));
      float dx = cosf(lean) * len * 0.5f, dy = sinf(lean) * len * 0.5f;
      CGPathMoveToPoint(needles[k % 3], NULL, x - dx, y - dy);
      CGPathAddLineToPoint(needles[k % 3], NULL, x + dx, y + dy);
    }
    CGContextSetLineCap(c, kCGLineCapRound);
    CGContextSetLineWidth(c, fmaxf(0.8f, band * 0.075f));
    for (int i = 0; i < 3; i++) {
      xmas_stroke(c, t, greens[i], 1.f);
      CGContextAddPath(c, needles[i]);
      CGContextStrokePath(c);
      CFRelease(needles[i]);
    }
  } else {
    CGMutablePathRef sh = CGPathCreateMutable(), bo = CGPathCreateMutable(), li = CGPathCreateMutable();
    for (int k = 0; k < 7; k++) {
      CGPoint at = CGPointMake((xmas_rand(seed, k * 3) - 0.5f) * band * 0.6f,
                               (xmas_rand(seed, k * 3 + 1) - 0.5f) * band * 0.6f);
      xmas_tuft(sh, bo, li, at, band * (0.2f + 0.13f * xmas_rand(seed, k * 3 + 2)));
    }
    xmas_fur(c, t, sh, bo, li);
    CFRelease(sh); CFRelease(bo); CFRelease(li);
  }
  CGImageRef img = CGBitmapContextCreateImage(c);
  CGContextRelease(c);
  return img;
}

// The caller owns the returned image.
static CGImageRef xmas_stamp(int kind, int variant, float band, struct xmas_tint t, float scale) {
  band = roundf(band * 2.f) / 2.f;
  pthread_mutex_lock(&g_stamp_lock);
  for (int i = 0; i < g_stamp_n; i++) {
    struct xmas_stamp* s = &g_stamps[i];
    if (s->kind == kind && s->variant == variant && s->band == band && s->dim == t.dim
        && s->grey == t.grey && s->scale == scale) {
      CGImageRef img = CGImageRetain(s->img);
      pthread_mutex_unlock(&g_stamp_lock);
      return img;
    }
  }
  CGImageRef img = xmas_render_stamp(kind, variant, band, t, scale);
  if (img) {
    if (g_stamp_n == XMAS_STAMP_CACHE) {   // full: drop the oldest
      CGImageRelease(g_stamps[0].img);
      memmove(g_stamps, g_stamps + 1, sizeof(g_stamps[0]) * (XMAS_STAMP_CACHE - 1));
      g_stamp_n--;
    }
    g_stamps[g_stamp_n++] = (struct xmas_stamp){ kind, variant, band, t.dim, t.grey, scale,
                                                 CGImageRetain(img) };
  }
  pthread_mutex_unlock(&g_stamp_lock);
  return img;
}

// Stamp a run of sprigs or tufts all the way round the middle of the band.
static void xmas_stamp_band(CGContextRef c, CGRect mid, float mrad, float band, int kind,
                            float step, float wander, struct xmas_tint t, uint32_t seed) {
  CGAffineTransform d = CGContextGetUserSpaceToDeviceSpaceTransform(c);
  float scale = fminf(4.f, fmaxf(1.f, ceilf(hypotf(d.a, d.b))));
  CGImageRef imgs[XMAS_VARIANTS];
  for (int v = 0; v < XMAS_VARIANTS; v++) imgs[v] = xmas_stamp(kind, v, band, t, scale);
  float S = xmas_stamp_size(kind, band), P = xmas_perimeter(mid, mrad);
  int n = (int)fmaxf(8.f, ceilf(P / step));
  for (int i = 0; i < n; i++) {
    CGPoint p, nrm; xmas_walk(mid, mrad, (i + xmas_rand(seed, i * 5) * 0.5f) * P / n, &p, &nrm);
    CGImageRef img = imgs[(int)(xmas_rand(seed, i * 5 + 1) * XMAS_VARIANTS) % XMAS_VARIANTS];
    if (!img) continue;
    CGPoint at = xmas_along(p, nrm, (xmas_rand(seed, i * 5 + 2) - 0.5f) * band * wander);
    float angle = atan2f(nrm.y, nrm.x) - (float)M_PI_2 + (xmas_rand(seed, i * 5 + 3) - 0.5f) * 0.5f
                + (xmas_rand(seed, i * 5 + 4) < 0.5f ? (float)M_PI : 0.f);
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, at.x, at.y);
    CGContextRotateCTM(c, angle);
    CGContextDrawImage(c, CGRectMake(-S * 0.5f, -S * 0.5f, S, S), img);
    CGContextRestoreGState(c);
  }
  for (int v = 0; v < XMAS_VARIANTS; v++) if (imgs[v]) CGImageRelease(imgs[v]);
}

// ---- garland ---------------------------------------------------------------

static const uint32_t xmas_lights[] = { 0xffff3b3b, 0xffffc83a, 0xff3fa9ff, 0xff4cdc6a, 0xffff6fc8 };

static void xmas_garland(CGContextRef c, CGRect win, float radius, float band,
                         bool focused, struct xmas_tint t, float tuck, uint32_t seed) {
  CGRect mid = CGRectInset(win, -band * 0.5f, -band * 0.5f);
  float mrad = radius + band * 0.5f, P = xmas_perimeter(mid, mrad);

  CGContextSaveGState(c);
  xmas_clip_ring(c, win, radius, band, tuck, band * 0.25f);

  // the bough under the needles
  CGMutablePathRef bough = CGPathCreateMutable();
  CGPathAddRoundedRect(bough, NULL, CGRectInset(win, -band * 0.5f + tuck * 0.5f, -band * 0.5f + tuck * 0.5f),
                       mrad - tuck * 0.5f, mrad - tuck * 0.5f);
  CGContextAddPath(c, bough);
  CGContextSetLineWidth(c, band + tuck);
  xmas_stroke(c, t, 0xff123d24, 1.f);
  CGContextStrokePath(c);
  CFRelease(bough);

  // needles: sprigs stamped along the bough
  xmas_stamp_band(c, mid, mrad, band, XMAS_SPRIG, band * 0.4f, 0.3f, t, seed);
  CGContextRestoreGState(c);

  // the light string swags gently along the garland
  float spacing = fmaxf(16.f, band * 3.f);
  int bulbs = (int)fmaxf(4.f, roundf(P / spacing));
  spacing = P / bulbs;
  CGMutablePathRef wire = CGPathCreateMutable();
  for (float s = 0.f; s <= P + 0.5f; s += 2.f) {
    CGPoint p, n; xmas_walk(mid, mrad, s, &p, &n);
    float sag = band * 0.22f * fabsf(sinf((float)M_PI * s / spacing)) - band * 0.1f;
    CGPoint q = xmas_along(p, n, -sag);
    if (s == 0.f) CGPathMoveToPoint(wire, NULL, q.x, q.y); else CGPathAddLineToPoint(wire, NULL, q.x, q.y);
  }
  CGContextSaveGState(c);
  xmas_clip_ring(c, win, radius, band, tuck, band);
  CGContextSetLineWidth(c, fmaxf(0.7f, band * 0.06f));
  xmas_stroke(c, t, 0xff1b2a1c, 0.9f);
  CGContextAddPath(c, wire);
  CGContextStrokePath(c);
  CFRelease(wire);

  bool glow = focused && t.dim < 0.01f && t.grey < 0.01f;
  int offset = (int)(xmas_rand(seed, 999) * 5.f);
  CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  for (int i = 0; i < bulbs; i++) {
    float s = (i + 0.0f) * spacing;
    CGPoint p, n; xmas_walk(mid, mrad, s, &p, &n);
    CGPoint at = xmas_along(p, n, band * 0.1f);
    uint32_t hex = xmas_lights[(i + offset) % 5];
    float r, g, b; xmas_rgb(t, hex, &r, &g, &b);
    if (glow) {
      CGFloat comps[8] = { r, g, b, 0.55f, r, g, b, 0.f };
      CGFloat locs[2] = { 0.f, 1.f };
      CGGradientRef grad = CGGradientCreateWithColorComponents(cs, comps, locs, 2);
      CGContextDrawRadialGradient(c, grad, at, 0.f, at, band * 1.1f, 0);
      CGGradientRelease(grad);
    }
    // the bulb hangs off the wire, pointing away from the window
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, at.x, at.y);
    CGContextRotateCTM(c, atan2f(n.y, n.x) - (float)M_PI_2 + (xmas_rand(seed, 2000 + i) - 0.5f) * 0.6f);
    float bw = fmaxf(3.f, band * 0.4f), bh = fmaxf(4.2f, band * 0.58f);
    xmas_fill(c, t, 0xff6b6b6b, 1.f);
    CGContextFillRect(c, CGRectMake(-bw * 0.28f, -bh * 0.12f, bw * 0.56f, bh * 0.3f));
    CGContextSetRGBFillColor(c, r, g, b, 1.f);
    CGContextFillEllipseInRect(c, CGRectMake(-bw * 0.5f, 0.f, bw, bh));
    CGContextSetRGBFillColor(c, 1.f, 1.f, 1.f, glow ? 0.75f : 0.35f);
    CGContextFillEllipseInRect(c, CGRectMake(-bw * 0.28f, bh * 0.45f, bw * 0.24f, bh * 0.32f));
    CGContextRestoreGState(c);
  }
  CGColorSpaceRelease(cs);
  CGContextRestoreGState(c);
}

// ---- gingerbread -----------------------------------------------------------

static void xmas_gingerbread(CGContextRef c, CGRect win, float radius, float band,
                             struct xmas_tint t, float tuck, uint32_t seed) {
  CGRect mid = CGRectInset(win, -band * 0.5f, -band * 0.5f);
  float mrad = radius + band * 0.5f, P = xmas_perimeter(mid, mrad);
  float period = fmaxf(8.f, band * 1.5f);
  int bumps = (int)fmaxf(8.f, roundf(P / period)); period = P / bumps;
  float amp = band * 0.16f;

  // a scalloped cutter edge round the outside, the window's own shape inside
  CGMutablePathRef cookie = CGPathCreateMutable();
  // one curve per scallop: a few hundred segments, not thousands
  for (int i = 0; i < bumps; i++) {
    CGPoint p, n, pm, nm;
    xmas_walk(mid, mrad, i * period, &p, &n);
    xmas_walk(mid, mrad, (i + 0.5f) * period, &pm, &nm);
    CGPoint q = xmas_along(p, n, band * 0.5f - amp);
    CGPoint top = xmas_along(pm, nm, band * 0.5f + amp * 2.4f);
    if (i == 0) CGPathMoveToPoint(cookie, NULL, q.x, q.y);
    CGPoint e, ne; xmas_walk(mid, mrad, (i + 1) * period, &e, &ne);
    CGPoint end = xmas_along(e, ne, band * 0.5f - amp);
    CGPathAddQuadCurveToPoint(cookie, NULL, top.x, top.y, end.x, end.y);
  }
  CGPathCloseSubpath(cookie);
  CGRect inner = CGRectInset(win, tuck, tuck);
  float irad = fmaxf(0.f, radius - tuck);
  CGPathAddRoundedRect(cookie, NULL, inner, irad, irad);

  CGContextSaveGState(c);
  CGContextAddPath(c, cookie);
  CGContextEOClip(c);
  xmas_fill(c, t, 0xffb8733d, 1.f);
  CGContextAddPath(c, cookie);
  CGContextEOFillPath(c);

  // baked edge: darker where the cutter pressed
  CGContextAddPath(c, cookie);
  CGContextSetLineWidth(c, fmaxf(1.5f, band * 0.32f));
  xmas_stroke(c, t, 0xff8a4f24, 0.85f);
  CGContextStrokePath(c);

  // speckles of spice
  CGMutablePathRef spice = CGPathCreateMutable();
  int n_spice = (int)(P / fmaxf(5.f, band * 0.6f));
  for (int i = 0; i < n_spice; i++) {
    CGPoint p, n; xmas_walk(mid, mrad, xmas_rand(seed, i * 3) * P, &p, &n);
    xmas_dot(spice, xmas_along(p, n, (xmas_rand(seed, i * 3 + 1) - 0.5f) * band * 0.9f),
             0.3f + 0.45f * xmas_rand(seed, i * 3 + 2));
  }
  xmas_fill(c, t, 0xff6e3a17, 0.45f);
  CGContextAddPath(c, spice);
  CGContextFillPath(c);
  CFRelease(spice);

  // royal icing: a squiggle down the middle and a dot in every scallop
  CGMutablePathRef icing = CGPathCreateMutable();
  // a half-wave per curve, swinging either side of the middle
  int halves = 2 * (int)fmaxf(4.f, roundf(P / fmaxf(6.f, band * 1.1f)));
  float half_wave = P / halves;
  for (int i = 0; i < halves; i++) {
    CGPoint p, n, pm, nm, e, ne;
    xmas_walk(mid, mrad, i * half_wave, &p, &n);
    xmas_walk(mid, mrad, (i + 0.5f) * half_wave, &pm, &nm);
    xmas_walk(mid, mrad, (i + 1) * half_wave, &e, &ne);
    CGPoint ctl = xmas_along(pm, nm, (i & 1 ? -1.f : 1.f) * band * 0.4f);
    if (i == 0) CGPathMoveToPoint(icing, NULL, p.x, p.y);
    CGPathAddQuadCurveToPoint(icing, NULL, ctl.x, ctl.y, e.x, e.y);
  }
  CGMutablePathRef dots = CGPathCreateMutable();
  for (int i = 0; i < bumps; i++) {
    CGPoint p, n; xmas_walk(mid, mrad, (i + 0.5f) * period, &p, &n);
    xmas_dot(dots, xmas_along(p, n, band * 0.38f), fmaxf(0.7f, band * 0.075f));
  }
  float iw = fmaxf(1.2f, band * 0.14f);
  CGContextSetLineCap(c, kCGLineCapRound);
  CGContextSetLineJoin(c, kCGLineJoinRound);
  CGContextSetLineWidth(c, iw);
  CGContextSaveGState(c);
  CGContextTranslateCTM(c, iw * 0.3f, -iw * 0.35f);
  xmas_stroke(c, t, 0xff5e3114, 0.35f);
  CGContextAddPath(c, icing); CGContextStrokePath(c);
  xmas_fill(c, t, 0xff5e3114, 0.35f);
  CGContextAddPath(c, dots); CGContextFillPath(c);
  CGContextRestoreGState(c);
  xmas_stroke(c, t, 0xfffffaf2, 1.f);
  CGContextAddPath(c, icing); CGContextStrokePath(c);
  xmas_fill(c, t, 0xfffffaf2, 1.f);
  CGContextAddPath(c, dots); CGContextFillPath(c);
  CFRelease(icing); CFRelease(dots);

  // gumdrop buttons on three corners
  static const uint32_t drops[3] = { 0xffe02f3c, 0xff2fa34f, 0xffe02f3c };
  const int corners[3] = { 0, 2, 3 };
  for (int i = 0; i < 3; i++) {
    CGPoint p, n; xmas_walk(mid, mrad, xmas_corner_at(mid, mrad, corners[i]), &p, &n);
    float r = fmaxf(2.f, band * 0.27f);
    xmas_fill(c, t, 0xff5e3114, 0.35f);
    CGContextFillEllipseInRect(c, CGRectMake(p.x - r + 0.6f, p.y - r - 0.8f, 2 * r, 2 * r));
    xmas_fill(c, t, drops[i], 1.f);
    CGContextFillEllipseInRect(c, CGRectMake(p.x - r, p.y - r, 2 * r, 2 * r));
    CGContextSetRGBFillColor(c, 1.f, 1.f, 1.f, 0.55f);
    CGContextFillEllipseInRect(c, CGRectMake(p.x - r * 0.5f, p.y + r * 0.1f, r * 0.55f, r * 0.45f));
  }

  // someone couldn't wait: a bite out of the top-right corner
  CGPoint p, n; xmas_walk(mid, mrad, xmas_corner_at(mid, mrad, 1), &p, &n);
  CGPoint tng = CGPointMake(-n.y, n.x);
  float br = band * 0.6f;
  CGMutablePathRef bite = CGPathCreateMutable();
  for (int i = -1; i <= 1; i++)
    xmas_dot(bite, CGPointMake(p.x + n.x * band * (0.55f - 0.1f * (i != 0)) + tng.x * i * br * 0.9f,
                               p.y + n.y * band * (0.55f - 0.1f * (i != 0)) + tng.y * i * br * 0.9f), br);
  CGContextAddPath(c, bite);
  CGContextSetLineWidth(c, fmaxf(1.5f, band * 0.3f));
  xmas_stroke(c, t, 0xff8a4f24, 1.f);
  CGContextStrokePath(c);
  CGContextSetBlendMode(c, kCGBlendModeClear);
  CGContextAddPath(c, bite);
  CGContextFillPath(c);
  CFRelease(bite);
  CGContextRestoreGState(c);
  CFRelease(cookie);
}

// ---- Santa -----------------------------------------------------------------

static float xmas_hat_width(float band) { return fminf(120.f, fmaxf(64.f, band * 6.5f)); }

static void xmas_santa(CGContextRef c, CGRect win, float radius, float band,
                       struct xmas_tint t, float tuck, uint32_t seed) {
  CGRect mid = CGRectInset(win, -band * 0.5f, -band * 0.5f);
  float mrad = radius + band * 0.5f;

  // the fur trim, all the way round
  CGContextSaveGState(c);
  xmas_clip_ring(c, win, radius, band, tuck, band * 0.35f);
  CGMutablePathRef base = CGPathCreateMutable();
  CGPathAddRoundedRect(base, NULL, CGRectInset(win, -band * 0.5f + tuck * 0.5f, -band * 0.5f + tuck * 0.5f),
                       mrad - tuck * 0.5f, mrad - tuck * 0.5f);
  CGContextAddPath(c, base);
  CGContextSetLineWidth(c, band + tuck);
  xmas_stroke(c, t, 0xffe9e3d9, 1.f);
  CGContextStrokePath(c);
  CFRelease(base);
  xmas_stamp_band(c, mid, mrad, band, XMAS_FLUFF, band * 0.38f, 0.35f, t, seed);
  CGContextRestoreGState(c);

  // the hat, perched on the top-left corner and leaning out diagonally
  CGRect outer = CGRectInset(win, -band, -band);
  float orad = radius + band;
  CGPoint corner = CGPointMake(CGRectGetMinX(outer) + orad * (1.f - (float)M_SQRT1_2),
                               CGRectGetMaxY(outer) - orad * (1.f - (float)M_SQRT1_2));
  float W = xmas_hat_width(band), H = W * 1.05f, brim = W * 0.27f;
  CGContextSaveGState(c);
  CGContextTranslateCTM(c, corner.x + brim * 0.3f, corner.y - brim * 0.3f);
  CGContextRotateCTM(c, (float)M_PI_4 + 0.08f);

  // the felt cone, its tip flopping over to one side
  CGMutablePathRef cone = CGPathCreateMutable();
  CGPoint tip = CGPointMake(0.62f * W, 0.56f * H);
  CGPathMoveToPoint(cone, NULL, -0.44f * W, 0.f);
  CGPathAddCurveToPoint(cone, NULL, -0.40f * W, 0.50f * H, -0.22f * W, 0.93f * H, 0.08f * W, 0.98f * H);
  CGPathAddCurveToPoint(cone, NULL, 0.36f * W, 1.03f * H, 0.58f * W, 0.84f * H, tip.x, tip.y);
  CGPathAddCurveToPoint(cone, NULL, 0.52f * W, 0.62f * H, 0.40f * W, 0.66f * H, 0.30f * W, 0.62f * H);
  CGPathAddCurveToPoint(cone, NULL, 0.32f * W, 0.40f * H, 0.44f * W, 0.25f * H, 0.44f * W, 0.f);
  CGPathCloseSubpath(cone);
  CGContextSaveGState(c);
  CGContextAddPath(c, cone);
  CGContextClip(c);
  float r0, g0, b0, r1, g1, b1;
  xmas_rgb(t, 0xffe3343c, &r0, &g0, &b0);
  xmas_rgb(t, 0xff9e121c, &r1, &g1, &b1);
  CGFloat comps[8] = { r0, g0, b0, 1.f, r1, g1, b1, 1.f };
  CGFloat locs[2] = { 0.f, 1.f };
  CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGGradientRef grad = CGGradientCreateWithColorComponents(cs, comps, locs, 2);
  CGContextDrawLinearGradient(c, grad, CGPointMake(-0.4f * W, 0.6f * H), CGPointMake(0.5f * W, 0.3f * H),
                              kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
  CGGradientRelease(grad);
  CGColorSpaceRelease(cs);
  // the crease where the tip folds over
  CGContextSetLineCap(c, kCGLineCapRound);
  CGContextSetLineWidth(c, W * 0.05f);
  xmas_stroke(c, t, 0xff6e0b12, 0.45f);
  CGContextMoveToPoint(c, 0.04f * W, 0.86f * H);
  CGContextAddQuadCurveToPoint(c, 0.22f * W, 0.72f * H, 0.30f * W, 0.62f * H);
  CGContextStrokePath(c);
  CGContextRestoreGState(c);
  CFRelease(cone);

  // pompom
  CGMutablePathRef sh2 = CGPathCreateMutable(), bo2 = CGPathCreateMutable(), li2 = CGPathCreateMutable();
  CGPoint pom = CGPointMake(tip.x + 0.02f * W, tip.y - 0.07f * W);
  float pr = W * 0.15f;
  xmas_tuft(sh2, bo2, li2, pom, pr);
  for (int i = 0; i < 9; i++) {
    float a = i * 2.f * (float)M_PI / 9.f;
    xmas_tuft(sh2, bo2, li2, CGPointMake(pom.x + cosf(a) * pr * 0.62f, pom.y + sinf(a) * pr * 0.62f), pr * 0.45f);
  }
  // the brim: a row of tufts in two layers
  for (int row = 0; row < 2; row++)
    for (int i = 0; i <= 14; i++) {
      float x = -0.5f * W + i * W / 14.f, y = (row ? 0.12f : -0.1f) * brim;
      xmas_tuft(sh2, bo2, li2, CGPointMake(x + (xmas_rand(seed, 500 + i + row * 20) - 0.5f) * W * 0.03f, y),
                brim * (0.44f + 0.12f * xmas_rand(seed, 600 + i + row * 20)));
    }
  xmas_fur(c, t, sh2, bo2, li2);
  CFRelease(sh2); CFRelease(bo2); CFRelease(li2);
  CGContextRestoreGState(c);
}

// ---- candy cane ------------------------------------------------------------

static void xmas_candy(CGContextRef c, CGRect win, float radius, float band,
                       struct xmas_tint t, float tuck) {
  CGRect mid = CGRectInset(win, -band * 0.5f, -band * 0.5f);
  float mrad = radius + band * 0.5f, P = xmas_perimeter(mid, mrad);
  CGContextSaveGState(c);
  xmas_clip_ring(c, win, radius, band, tuck, 0.f);
  xmas_fill(c, t, 0xfffbf7f2, 1.f);
  CGContextFillRect(c, CGRectInset(win, -band * 2.f, -band * 2.f));

  float period = fmaxf(10.f, band * 1.6f);
  int n = (int)fmaxf(4.f, roundf(P / period)); period = P / n;
  float skew = band * 0.9f, depth = band * 0.5f + tuck;
  CGMutablePathRef red = CGPathCreateMutable(), thin = CGPathCreateMutable();
  for (int i = 0; i < n; i++) {
    for (int pass = 0; pass < 2; pass++) {
      CGMutablePathRef into = pass ? thin : red;
      float s0 = i * period + (pass ? period * 0.62f : 0.f), w = period * (pass ? 0.12f : 0.42f);
      CGPoint pa, na, pb, nb, pc, nc, pd, nd;
      xmas_walk(mid, mrad, s0, &pa, &na);
      xmas_walk(mid, mrad, s0 + w, &pb, &nb);
      xmas_walk(mid, mrad, s0 + w + skew, &pc, &nc);
      xmas_walk(mid, mrad, s0 + skew, &pd, &nd);
      CGPoint a = xmas_along(pa, na, -depth), b = xmas_along(pb, nb, -depth);
      CGPoint cc = xmas_along(pc, nc, band * 0.6f), d = xmas_along(pd, nd, band * 0.6f);
      CGPathMoveToPoint(into, NULL, a.x, a.y);
      CGPathAddLineToPoint(into, NULL, b.x, b.y);
      CGPathAddLineToPoint(into, NULL, cc.x, cc.y);
      CGPathAddLineToPoint(into, NULL, d.x, d.y);
      CGPathCloseSubpath(into);
    }
  }
  xmas_fill(c, t, 0xffd8202f, 1.f); CGContextAddPath(c, red);  CGContextFillPath(c);
  xmas_fill(c, t, 0xff2c9a4a, 1.f); CGContextAddPath(c, thin); CGContextFillPath(c);
  CFRelease(red); CFRelease(thin);

  // round it like a stick of sugar: shade both edges, a gloss line on top
  CGMutablePathRef edge = CGPathCreateMutable();
  CGPathAddRoundedRect(edge, NULL, CGRectInset(win, -band, -band), radius + band, radius + band);
  CGContextAddPath(c, edge);
  CGContextSetLineWidth(c, band * 0.45f);
  xmas_stroke(c, t, 0xff3a0d12, 0.22f);
  CGContextStrokePath(c);
  CFRelease(edge);
  CGMutablePathRef gloss = CGPathCreateMutable();
  CGPathAddRoundedRect(gloss, NULL, CGRectInset(win, -band * 0.7f, -band * 0.7f), radius + band * 0.7f, radius + band * 0.7f);
  CGContextAddPath(c, gloss);
  CGContextSetLineWidth(c, fmaxf(0.8f, band * 0.1f));
  CGContextSetRGBStrokeColor(c, 1.f, 1.f, 1.f, 0.45f * (1.f - t.dim));
  CGContextStrokePath(c);
  CFRelease(gloss);
  CGContextRestoreGState(c);
}

// ---- entry points ----------------------------------------------------------

float xmas_extra_padding(float band) {
  if (!isfinite(band) || band < 2.f) band = 2.f;
  switch (g_xmas_style) {
    case XMAS_GARLAND: return band * 0.6f;
    case XMAS_SANTA:   return xmas_hat_width(band) * 1.15f;
    case XMAS_GINGERBREAD:
    case XMAS_CANDY:   return 2.f;
    default:           return 0.f;
  }
}

void xmas_draw(CGContextRef ctx, CGRect win, float radius, float band,
               bool focused, float dim, float grey, float tuck, uint32_t seed) {
  if (!ctx || !isfinite(band) || !isfinite(radius) || !isfinite(tuck)
      || !isfinite(win.origin.x) || !isfinite(win.origin.y)
      || !isfinite(win.size.width) || !isfinite(win.size.height)
      || win.size.width <= 0 || win.size.height <= 0) return;
  if (band < 2.f) band = 2.f;
  radius = fmaxf(0.f, fminf(radius, fminf(win.size.width, win.size.height) * 0.5f));
  if (tuck < 1.f) tuck = 1.f;
  float half = fminf(win.size.width, win.size.height) * 0.5f - 2.f;
  if (tuck > half) tuck = half > 1.f ? half : 1.f;
  struct xmas_tint t = { isfinite(dim) ? fminf(fmaxf(dim, 0.f), 1.f) : 0.f,
                         isfinite(grey) ? fminf(fmaxf(grey, 0.f), 1.f) : 0.f };

  CGContextSaveGState(ctx);
  CGContextSetAlpha(ctx, 1.f);
  switch (g_xmas_style) {
    case XMAS_GARLAND:     xmas_garland(ctx, win, radius, band, focused, t, tuck, seed); break;
    case XMAS_GINGERBREAD: xmas_gingerbread(ctx, win, radius, band, t, tuck, seed); break;
    case XMAS_SANTA:       xmas_santa(ctx, win, radius, band, t, tuck, seed); break;
    case XMAS_CANDY:       xmas_candy(ctx, win, radius, band, t, tuck); break;
    default: break;
  }
  CGContextRestoreGState(ctx);
}
