// Renders every Christmas outfit around a mock window, into one PNG, and
// times a full-screen redraw of each. Usage: xmas-preview out.png
#include <ApplicationServices/ApplicationServices.h>
#include <mach/mach_time.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "misc/xmas.h"

static void write_image(CGContextRef c, const char* path) {
  CGImageRef img = CGBitmapContextCreateImage(c);
  CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8*)path, strlen(path), false);
  CGImageDestinationRef dest = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, NULL);
  assert(dest); CGImageDestinationAddImage(dest, img, NULL); assert(CGImageDestinationFinalize(dest));
  CFRelease(dest); CFRelease(url); CGImageRelease(img);
}

static CGContextRef canvas(int w, int h, int scale) {
  CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c = CGBitmapContextCreate(NULL, w * scale, h * scale, 8, 0, cs,
      kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
  CGColorSpaceRelease(cs);
  assert(c);
  CGContextScaleCTM(c, scale, scale);   // bottom-left origin, like a border window
  return c;
}

// The window sits above its border, as it does on screen.
static void mock_window(CGContextRef c, CGRect r, float radius) {
  CGPathRef p = CGPathCreateWithRoundedRect(r, radius, radius, NULL);
  CGContextSetRGBFillColor(c, 1, 1, 1, 1);
  CGContextAddPath(c, p); CGContextFillPath(c);
  CGContextSaveGState(c);
  CGContextAddPath(c, p); CGContextClip(c);
  CGContextSetRGBFillColor(c, .95, .95, .96, 1);
  CGContextFillRect(c, CGRectMake(r.origin.x, CGRectGetMaxY(r) - 28, r.size.width, 28));
  const float tl[3][3] = { {1, .37, .34}, {1, .74, .18}, {.16, .79, .26} };
  for (int i = 0; i < 3; i++) {
    CGContextSetRGBFillColor(c, tl[i][0], tl[i][1], tl[i][2], 1);
    CGContextFillEllipseInRect(c, CGRectMake(r.origin.x + 12 + i * 20, CGRectGetMaxY(r) - 20, 12, 12));
  }
  CGContextSetRGBFillColor(c, .86, .86, .88, 1);
  for (int i = 0; i < 5; i++)
    CGContextFillRect(c, CGRectMake(r.origin.x + 20, CGRectGetMaxY(r) - 56 - i * 18,
                                    r.size.width * (0.7f - i * 0.08f), 8));
  CGContextRestoreGState(c);
  CGPathRelease(p);
}

int main(int argc, char** argv) {
  const char* out = argc > 1 ? argv[1] : "xmas-preview.png";
  const int W = 1120, H = 900;
  CGContextRef c = canvas(W, H, 2);
  CGContextSetRGBFillColor(c, .16, .22, .33, 1);
  CGContextFillRect(c, CGRectMake(0, 0, W, H));
  const CGRect wins[4] = {
    { {110, 520}, {380, 250} }, { {640, 520}, {380, 250} },
    { {110, 110}, {380, 250} }, { {640, 110}, {380, 250} },
  };
  const int styles[4] = { XMAS_ICE, XMAS_GARLAND, XMAS_GINGERBREAD, XMAS_CANDY };
  for (int i = 0; i < 4; i++) {
    g_xmas_style = styles[i];
    CGContextBeginTransparencyLayer(c, NULL);   // each border is its own window
    xmas_draw(c, styles[i], wins[i], 14, 14, true, 0, 0, 14, 1234 + i);
    CGContextEndTransparencyLayer(c);
    mock_window(c, wins[i], 14);
  }
  write_image(c, out);
  CGContextRelease(c);

  // full-screen redraw cost, the worst case on every focus change
  mach_timebase_info_data_t tb; mach_timebase_info(&tb);
  CGContextRef big = canvas(1760, 1160, 2);
  for (int s = 0; s < XMAS_STYLE_COUNT; s++) {
    g_xmas_style = s;
    uint64_t t0 = mach_absolute_time();
    for (int k = 0; k < 5; k++)
      xmas_draw(big, s, CGRectMake(120, 120, 1512, 920), 14, 14, k & 1, k & 1 ? 0 : 0.35f, 0, 14, 7);
    double ms = (mach_absolute_time() - t0) * tb.numer / (double)tb.denom / 1e6 / 5;
    printf("%-12s %.1f ms\n", g_xmas_style_names[s], ms);
  }
  CGContextRelease(big);
  return 0;
}
