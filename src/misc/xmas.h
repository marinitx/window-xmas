#pragma once
#include <CoreGraphics/CoreGraphics.h>
#include <stdbool.h>
#include <stdint.h>

// Christmas outfits for windows.
//
// Everything sits in the ring between the window and that rect
// grown by `band`, so it follows the window's real corner radius. The Santa
// hat is the one exception: it perches on the top-left corner, outside the
// ring, so the border window grows by xmas_extra_padding() to make room.
//
// Drawing coordinates are the border window's: bottom-left origin, so the top
// of the window on screen is CGRectGetMaxY(win).

enum xmas_style {
  XMAS_SANTA = 0,    // fluffy fur trim and a Santa hat on the corner
  XMAS_GARLAND,      // fir garland with fairy lights
  XMAS_GINGERBREAD,  // gingerbread cookie with royal icing, one bite missing
  XMAS_CANDY,        // candy cane stripes
  XMAS_STYLE_COUNT
};

extern int g_xmas_style;                  // enum xmas_style
extern const char* g_xmas_style_names[];  // as typed in "xmas=<name>"

/// Extra transparent room the border window needs beyond the band.
float xmas_extra_padding(float band);

/// Draw the current outfit. `seed` keeps per-window details (light colours,
/// sprinkles) stable across redraws. dim and grey darken or
/// drain unfocused windows, keeping the outfit opaque.
void xmas_draw(CGContextRef ctx, CGRect win, float radius, float band,
               bool focused, float dim, float grey, float tuck, uint32_t seed);
