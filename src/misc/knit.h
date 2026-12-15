#pragma once
#include <stdbool.h>

// Settings shared by every outfit, the renderer and the menu bar.
//
// The names keep the "knit" prefix of Window Sweaters, the project this one
// grew from; the outfits themselves live in xmas.c.

extern bool g_knit_on;              // master on/off, driven by the menu bar

float knit_current_width(void);     // defined in main.c

/// How far the outfit continues UNDER the window edge. Hidden while still;
/// during a drag the border window lags the real one by a frame, and this is
/// what stops bare desktop showing through on the trailing edge.
extern float g_knit_tuck;

/// How much an unfocused window's outfit is darkened, 0..1. This darkens
/// rather than fading, so the desktop never shows through it.
extern float g_knit_dim;

/// How much an unfocused window's outfit is greyed, 0..1. 1 is fully grey.
extern float g_knit_grey;

/// The menu's "Dimmed" look for windows in the background.
#define KNIT_INACTIVE_DIM 0.35f
