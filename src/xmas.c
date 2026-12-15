#include "misc/xmas.h"
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

int g_xmas_style = XMAS_ICE;
const char* g_xmas_style_names[] = { "ice", "garland", "gingerbread", "candy" };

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

// ---- stamps ----------------------------------------------------------------
//
// Fir needles are thousands of tiny shapes: drawn one by one they cost
// hundreds of milliseconds per full-screen redraw. Instead a few sprigs are
// drawn once, cached, and stamped along the band, rotated to follow
// it, so a redraw is a few hundred small image draws.

enum { XMAS_SPRIG = 0 };
#define XMAS_VARIANTS 3
#define XMAS_STAMP_CACHE 32

struct xmas_stamp { int kind, variant; float band, dim, grey, scale; CGImageRef img; };
static struct xmas_stamp g_stamps[XMAS_STAMP_CACHE];
static int g_stamp_n = 0;
static pthread_mutex_t g_stamp_lock = PTHREAD_MUTEX_INITIALIZER;

static float xmas_stamp_size(int kind, float band) {
  (void)kind;
  return band * 1.6f;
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

// Stamp a run of sprigs all the way round the middle of the band.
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

// ---- ice -------------------------------------------------------------------
//
// Glass rather than paint: the band is translucent, so whatever is behind
// the window shows through, tinted cold. Light comes from the upper left, as
// it does for the rest of macOS: a bright rim on the outer edge, a sheen along
// the top, and a few diagonal glints. A thin, smooth layer of snow sits on
// top, and clear icicles hang below.

// How far the snow may rise above the band, and icicles hang below it.
static float xmas_ice_reach(float band) { return fmaxf(10.f, band * 1.7f); }

// The top edge of the band's outer rounded rect at x, so the snow follows the
// corners down rather than ending in a square shoulder.
static float xmas_outer_top(CGRect outer, float orad, float x) {
  float x0 = CGRectGetMinX(outer) + orad, x1 = CGRectGetMaxX(outer) - orad;
  float dx = x < x0 ? x0 - x : x > x1 ? x - x1 : 0.f;
  if (dx <= 0.f) return CGRectGetMaxY(outer);
  return CGRectGetMaxY(outer) - orad + sqrtf(fmaxf(0.f, orad * orad - dx * dx));
}

static void xmas_gradient(CGContextRef c, struct xmas_tint t, uint32_t from, float a0,
                          uint32_t to, float a1, CGPoint p0, CGPoint p1) {
  float r0, g0, b0, r1, g1, b1;
  xmas_rgb(t, from, &r0, &g0, &b0);
  xmas_rgb(t, to, &r1, &g1, &b1);
  CGFloat comps[8] = { r0, g0, b0, a0, r1, g1, b1, a1 };
  CGFloat locs[2] = { 0.f, 1.f };
  CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGGradientRef grad = CGGradientCreateWithColorComponents(cs, comps, locs, 2);
  CGContextDrawLinearGradient(c, grad, p0, p1, 0);
  CGGradientRelease(grad);
  CGColorSpaceRelease(cs);
}

// A seamless tile of frost, in device pixels: fine white specks and a few
// soft hazy patches, transparent in between. White on clear, so neither the
// outfit's colours nor greying apply; dimming lowers its alpha. One per scale.
#define XMAS_FROST_TILE 128
static CGImageRef g_frost[5];
static pthread_mutex_t g_frost_lock = PTHREAD_MUTEX_INITIALIZER;

static CGImageRef xmas_frost_tile(float scale) {
  int s = (int)fminf(4.f, fmaxf(1.f, scale));
  pthread_mutex_lock(&g_frost_lock);
  if (!g_frost[s]) {
    int n = XMAS_FROST_TILE;
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, n, n, 8, 0, cs,
        kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
    CGColorSpaceRelease(cs);
    if (c) {
      // every mark is drawn at each wrap offset, so the tile stays seamless
      for (int i = 0; i < 70 + 40 * s; i++) {
        float x = xmas_rand(0xf205u, i * 4) * n, y = xmas_rand(0xf205u, i * 4 + 1) * n;
        bool haze = i % 11 == 0;
        float r = haze ? s * (2.5f + 3.f * xmas_rand(0xf205u, i * 4 + 2))
                       : s * (0.25f + 0.55f * xmas_rand(0xf205u, i * 4 + 2));
        float a = haze ? 0.07f : 0.2f + 0.45f * xmas_rand(0xf205u, i * 4 + 3);
        CGContextSetRGBFillColor(c, 1.f, 1.f, 1.f, a);
        for (int oy = -1; oy <= 1; oy++)
          for (int ox = -1; ox <= 1; ox++)
            CGContextFillEllipseInRect(c, CGRectMake(x + ox * n - r, y + oy * n - r, 2 * r, 2 * r));
      }
      g_frost[s] = CGBitmapContextCreateImage(c);
      CGContextRelease(c);
    }
  }
  CGImageRef img = g_frost[s] ? CGImageRetain(g_frost[s]) : NULL;
  pthread_mutex_unlock(&g_frost_lock);
  return img;
}

static void xmas_ice(CGContextRef c, CGRect win, float radius, float band,
                     struct xmas_tint t, float tuck, uint32_t seed) {
  CGRect mid = CGRectInset(win, -band * 0.5f, -band * 0.5f);
  float mrad = radius + band * 0.5f, P = xmas_perimeter(mid, mrad);
  CGRect outer = CGRectInset(win, -band, -band);
  float orad = radius + band, reach = xmas_ice_reach(band);

  // the glass: a cold, see-through tint, a touch denser towards the window
  CGContextSaveGState(c);
  xmas_clip_ring(c, win, radius, band, tuck, 0.f);
  xmas_fill(c, t, 0xffcfe4f5, 0.30f);
  CGContextFillRect(c, CGRectInset(win, -band * 2.f, -band * 2.f));
  CGMutablePathRef depth = CGPathCreateMutable();
  CGPathAddRoundedRect(depth, NULL, win, radius, radius);
  CGContextAddPath(c, depth);
  CGContextSetLineWidth(c, band * 0.9f);
  xmas_stroke(c, t, 0xff8fb6da, 0.22f);
  CGContextStrokePath(c);

  // frost: a fine icy grain, tiled down each side so the work stays narrow
  // (a tiled draw fills its clip's whole bounding box)
  CGAffineTransform dev = CGContextGetUserSpaceToDeviceSpaceTransform(c);
  float scale = fminf(4.f, fmaxf(1.f, ceilf(hypotf(dev.a, dev.b))));
  CGImageRef grain = xmas_frost_tile(scale);
  if (grain) {
    float tile = XMAS_FROST_TILE / scale, strip = band + tuck;
    const CGRect sides[4] = {
      CGRectMake(CGRectGetMinX(outer), CGRectGetMaxY(win) - tuck, outer.size.width, strip),
      CGRectMake(CGRectGetMinX(outer), CGRectGetMinY(outer), outer.size.width, strip),
      CGRectMake(CGRectGetMinX(outer), CGRectGetMinY(win) + tuck, strip, win.size.height - 2 * tuck),
      CGRectMake(CGRectGetMaxX(win) - tuck, CGRectGetMinY(win) + tuck, strip, win.size.height - 2 * tuck),
    };
    CGContextSetAlpha(c, 1.f - t.dim);
    for (int i = 0; i < 4; i++) {
      CGContextSaveGState(c);
      CGContextClipToRect(c, sides[i]);
      CGContextDrawTiledImage(c, CGRectMake(0.f, 0.f, tile, tile), grain);
      CGContextRestoreGState(c);
    }
    CGContextSetAlpha(c, 1.f);
    CGImageRelease(grain);
  }

  // bevel: the glass catches more light at its outer edge, and is deeper
  // and bluer where it meets the window
  CGMutablePathRef bevel = CGPathCreateMutable();
  CGPathAddRoundedRect(bevel, NULL, outer, orad, orad);
  for (int i = 0; i < 3; i++) {
    CGContextAddPath(c, bevel);
    CGContextSetLineWidth(c, band * (1.f - 0.35f * i));
    CGContextSetRGBStrokeColor(c, 1.f, 1.f, 1.f, 0.08f * (1.f - t.dim));
    CGContextStrokePath(c);
  }
  CFRelease(bevel);
  for (int i = 0; i < 2; i++) {
    CGContextAddPath(c, depth);
    CGContextSetLineWidth(c, band * (0.7f - 0.3f * i));
    xmas_stroke(c, t, 0xff4f7fb0, 0.08f);
    CGContextStrokePath(c);
  }
  CFRelease(depth);

  // sheen along the top and down the left, where the light falls
  CGContextSaveGState(c);
  CGContextClipToRect(c, CGRectMake(CGRectGetMinX(outer), CGRectGetMaxY(win) - tuck,
                                    outer.size.width, band + tuck));
  xmas_gradient(c, t, 0xffffffff, 0.55f, 0xffffffff, 0.f,
                CGPointMake(0.f, CGRectGetMaxY(outer)), CGPointMake(0.f, CGRectGetMaxY(win)));
  CGContextRestoreGState(c);
  CGContextSaveGState(c);
  CGContextClipToRect(c, CGRectMake(CGRectGetMinX(outer), CGRectGetMinY(outer),
                                    band + tuck, outer.size.height));
  xmas_gradient(c, t, 0xffffffff, 0.3f, 0xffffffff, 0.f,
                CGPointMake(CGRectGetMinX(outer), 0.f), CGPointMake(CGRectGetMinX(win), 0.f));
  CGContextRestoreGState(c);

  // glints: pairs of diagonal streaks, as light catches a pane
  CGMutablePathRef glints = CGPathCreateMutable();
  float spacing = fmaxf(60.f, band * 10.f);
  int n = (int)fmaxf(2.f, roundf(P / spacing));
  for (int i = 0; i < n; i++) {
    CGPoint p, nrm;
    xmas_walk(mid, mrad, (i + xmas_rand(seed, 7000 + i) * 0.6f) * P / n, &p, &nrm);
    float len = band * (1.1f + 0.6f * xmas_rand(seed, 7100 + i));
    for (int k = 0; k < 2; k++) {
      float off = k ? band * 0.32f : 0.f, w = k ? band * 0.04f : band * 0.09f;
      CGPoint a = CGPointMake(p.x + off - len * 0.35f, p.y - len * 0.35f);
      CGPathMoveToPoint(glints, NULL, a.x - w, a.y + w);
      CGPathAddLineToPoint(glints, NULL, a.x + len * 0.7f - w, a.y + len * 0.7f + w);
      CGPathAddLineToPoint(glints, NULL, a.x + len * 0.7f + w, a.y + len * 0.7f - w);
      CGPathAddLineToPoint(glints, NULL, a.x + w, a.y - w);
      CGPathCloseSubpath(glints);
    }
  }
  CGContextSetRGBFillColor(c, 1.f, 1.f, 1.f, 0.22f * (1.f - t.dim));
  CGContextAddPath(c, glints);
  CGContextFillPath(c);
  CFRelease(glints);
  CGContextRestoreGState(c);

  // the cut edge of the glass: a crisp bright rim, and a fainter one inside it
  CGMutablePathRef rim = CGPathCreateMutable();
  CGPathAddRoundedRect(rim, NULL, CGRectInset(outer, 0.5f, 0.5f), orad - 0.5f, orad - 0.5f);
  CGContextAddPath(c, rim);
  CGContextSetLineWidth(c, 1.f);
  CGContextSetRGBStrokeColor(c, 1.f, 1.f, 1.f, 0.75f * (1.f - t.dim));
  CGContextStrokePath(c);
  CFRelease(rim);
  CGMutablePathRef inner_rim = CGPathCreateMutable();
  float in = band * 0.3f;
  CGPathAddRoundedRect(inner_rim, NULL, CGRectInset(outer, in, in), orad - in, orad - in);
  CGContextAddPath(c, inner_rim);
  CGContextSetLineWidth(c, 0.75f);
  CGContextSetRGBStrokeColor(c, 1.f, 1.f, 1.f, 0.22f * (1.f - t.dim));
  CGContextStrokePath(c);
  CFRelease(inner_rim);

  // dispersion: light splits at both cut edges, a rose and a cyan fringe
  // just inside the rim, and the same pair, swapped, just outside the window
  struct { float inset; uint32_t hex; float alpha; } fringes[] = {
    { 1.7f, 0xffff6fae, 0.55f }, { 2.8f, 0xff6fe3ff, 0.5f }, { 3.9f, 0xffb59bff, 0.3f },
    { band - 1.6f, 0xff6fe3ff, 0.45f }, { band - 2.6f, 0xffff6fae, 0.4f },
  };
  CGContextSaveGState(c);
  CGContextSetLineWidth(c, fmaxf(0.8f, band * 0.08f));
  for (size_t i = 0; i < sizeof fringes / sizeof fringes[0]; i++) {
    float f = fminf(fringes[i].inset, band - 0.5f);
    if (f <= 0.5f) continue;
    CGMutablePathRef fringe = CGPathCreateMutable();
    CGPathAddRoundedRect(fringe, NULL, CGRectInset(outer, f, f), fmaxf(0.f, orad - f), fmaxf(0.f, orad - f));
    CGContextAddPath(c, fringe);
    xmas_stroke(c, t, fringes[i].hex, fringes[i].alpha);
    CGContextStrokePath(c);
    CFRelease(fringe);
  }
  CGContextRestoreGState(c);

  // splay: a soft bloom spreading out from the rim, and bright specular arcs
  // where the light strikes the top-left corner and leaves at the bottom-right
  for (int i = 1; i <= 3; i++) {
    float g = i * fmaxf(1.f, band * 0.12f);
    CGMutablePathRef bloom = CGPathCreateMutable();
    CGPathAddRoundedRect(bloom, NULL, CGRectInset(outer, -g, -g), orad + g, orad + g);
    CGContextAddPath(c, bloom);
    CGContextSetLineWidth(c, fmaxf(1.5f, band * 0.15f));
    CGContextSetRGBStrokeColor(c, 0.85f, 0.94f, 1.f, (0.13f - 0.035f * i) * (1.f - t.dim));
    CGContextStrokePath(c);
    CFRelease(bloom);
  }
  const struct { float cx, cy, a0, a1, alpha; } arcs[2] = {
    { CGRectGetMinX(outer) + orad, CGRectGetMaxY(outer) - orad, 0.58f, 0.95f, 0.95f },   // top left
    { CGRectGetMaxX(outer) - orad, CGRectGetMinY(outer) + orad, 1.58f, 1.95f, 0.55f },   // bottom right
  };
  CGContextSetLineCap(c, kCGLineCapRound);
  for (int i = 0; i < 2; i++) {
    float r = fmaxf(1.f, orad - 1.2f);
    for (int pass = 0; pass < 2; pass++) {
      CGContextBeginPath(c);
      CGContextAddArc(c, arcs[i].cx, arcs[i].cy, r, arcs[i].a0 * (float)M_PI, arcs[i].a1 * (float)M_PI, 0);
      CGContextSetLineWidth(c, pass ? fmaxf(1.2f, band * 0.12f) : fmaxf(4.f, band * 0.45f));
      CGContextSetRGBStrokeColor(c, 1.f, 1.f, 1.f, arcs[i].alpha * (pass ? 1.f : 0.25f) * (1.f - t.dim));
      CGContextStrokePath(c);
    }
  }

  // clear icicles along the bottom edge, longer and shorter
  float y0 = CGRectGetMinY(outer) + 1.f;
  float from = CGRectGetMinX(outer) + orad * 0.8f, to = CGRectGetMaxX(outer) - orad * 0.8f;
  float gap = fmaxf(8.f, band * 1.0f);
  CGMutablePathRef ice = CGPathCreateMutable(), gleam = CGPathCreateMutable(), shade = CGPathCreateMutable();
  int k = 0;
  for (float x = from + gap * 0.5f; x < to; x += gap * (0.7f + 0.7f * xmas_rand(seed, 3000 + k)), k++) {
    if (xmas_rand(seed, 3100 + k) < 0.35f) continue;   // gaps, as real eaves have
    float len = band * 0.6f + (reach - band * 0.6f) * powf(xmas_rand(seed, 3200 + k), 1.2f);
    float w = fmaxf(2.f, band * (0.34f + 0.16f * xmas_rand(seed, 3300 + k)));
    float tip = x + (xmas_rand(seed, 3400 + k) - 0.5f) * w * 0.4f;
    CGPathMoveToPoint(ice, NULL, x - w * 0.5f, y0);
    CGPathAddQuadCurveToPoint(ice, NULL, x - w * 0.3f, y0 - len * 0.55f, tip, y0 - len);
    CGPathAddQuadCurveToPoint(ice, NULL, x + w * 0.3f, y0 - len * 0.55f, x + w * 0.5f, y0);
    CGPathCloseSubpath(ice);
    CGPathMoveToPoint(gleam, NULL, x - w * 0.22f, y0 - len * 0.08f);
    CGPathAddQuadCurveToPoint(gleam, NULL, x - w * 0.15f, y0 - len * 0.45f, tip - w * 0.04f, y0 - len * 0.8f);
    CGPathMoveToPoint(shade, NULL, x + w * 0.38f, y0 - len * 0.05f);
    CGPathAddQuadCurveToPoint(shade, NULL, x + w * 0.22f, y0 - len * 0.5f, tip + w * 0.05f, y0 - len * 0.85f);
  }
  CGContextSaveGState(c);
  CGContextAddPath(c, ice);
  CGContextClip(c);
  xmas_gradient(c, t, 0xffe4f2fc, 0.85f, 0xffa9cdea, 0.45f,
                CGPointMake(0.f, y0), CGPointMake(0.f, y0 - reach));
  CGContextRestoreGState(c);
  CGContextSetLineCap(c, kCGLineCapRound);
  CGContextSetLineWidth(c, fmaxf(0.6f, band * 0.05f));
  xmas_stroke(c, t, 0xff6f9cc6, 0.35f);
  CGContextAddPath(c, shade);
  CGContextStrokePath(c);
  CGContextSetLineWidth(c, fmaxf(0.7f, band * 0.07f));
  CGContextSetRGBStrokeColor(c, 1.f, 1.f, 1.f, 0.9f * (1.f - t.dim));
  CGContextAddPath(c, gleam);
  CGContextStrokePath(c);
  CFRelease(ice); CFRelease(gleam); CFRelease(shade);

  // a thin, smooth layer of snow on top, rounding over both corners
  float left = CGRectGetMinX(outer), right = CGRectGetMaxX(outer);
  float p1 = xmas_rand(seed, 4000) * 6.28f, p2 = xmas_rand(seed, 4001) * 6.28f;
  float f1 = 6.28f / fmaxf(60.f, band * 14.f), f2 = 6.28f / fmaxf(25.f, band * 5.f);
  float taper_len = fmaxf(orad, band * 2.5f);
  float corner_y = CGRectGetMaxY(outer) - orad;
  CGMutablePathRef snow = CGPathCreateMutable();
  // its foot hugs the glass, so it reads as resting on it
  CGPathMoveToPoint(snow, NULL, left, corner_y);
  for (float x = left; ; x += 2.f) {
    if (x > right) x = right;
    float edge = fminf(x - left, right - x);
    float taper = edge >= taper_len ? 1.f : sinf((float)M_PI_2 * edge / taper_len);
    float heap = band * (0.36f + 0.12f * sinf(x * f1 + p1) + 0.06f * sinf(x * f2 + p2));
    CGPathAddLineToPoint(snow, NULL, x, xmas_outer_top(outer, orad, x) + heap * taper);
    if (x >= right) break;
  }
  for (float x = right; ; x -= 2.f) {
    if (x < left) x = left;
    float edge = fminf(x - left, right - x);
    float taper = edge >= taper_len ? 1.f : sinf((float)M_PI_2 * edge / taper_len);
    float sink = band * 0.22f * taper;   // a little way down onto the glass
    CGPathAddLineToPoint(snow, NULL, x, xmas_outer_top(outer, orad, x) - sink);
    if (x <= left) break;
  }
  CGPathCloseSubpath(snow);
  CGContextSaveGState(c);
  CGContextAddPath(c, snow);
  CGContextClip(c);
  xmas_gradient(c, t, 0xfffdfeff, 0.97f, 0xffdbe7f2, 0.95f,
                CGPointMake(0.f, CGRectGetMaxY(outer) + band * 0.5f),
                CGPointMake(0.f, CGRectGetMaxY(outer) - band * 0.25f));
  CGContextRestoreGState(c);
  CFRelease(snow);

  // a few frost crystals glinting on the glass
  CGMutablePathRef frost = CGPathCreateMutable();
  int crystals = (int)(P / fmaxf(30.f, band * 5.f));
  for (int i = 0; i < crystals; i++) {
    CGPoint p, nrm;
    xmas_walk(mid, mrad, xmas_rand(seed, 8000 + i) * P, &p, &nrm);
    CGPoint at = xmas_along(p, nrm, (xmas_rand(seed, 8100 + i) - 0.2f) * band * 0.6f);
    float r = band * (0.12f + 0.1f * xmas_rand(seed, 8200 + i));
    for (int arm = 0; arm < 3; arm++) {
      float a = arm * (float)M_PI / 3.f + xmas_rand(seed, 8300 + i);
      CGPathMoveToPoint(frost, NULL, at.x - cosf(a) * r, at.y - sinf(a) * r);
      CGPathAddLineToPoint(frost, NULL, at.x + cosf(a) * r, at.y + sinf(a) * r);
    }
  }
  CGContextSetLineWidth(c, fmaxf(0.5f, band * 0.045f));
  CGContextSetRGBStrokeColor(c, 1.f, 1.f, 1.f, 0.7f * (1.f - t.dim));
  CGContextAddPath(c, frost);
  CGContextStrokePath(c);
  CFRelease(frost);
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
    case XMAS_ICE:     return xmas_ice_reach(band) + 2.f;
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
    case XMAS_ICE:         xmas_ice(ctx, win, radius, band, t, tuck, seed); break;
    case XMAS_CANDY:       xmas_candy(ctx, win, radius, band, t, tuck); break;
    default: break;
  }
  CGContextRestoreGState(ctx);
}
