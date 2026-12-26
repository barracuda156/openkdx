#pragma once

#include "../agar.hpp"

// Agar's OpenGL drivers fill a rectangle one pixel short each way and put
// lines on pixel edges. These cover the same pixels under every driver.
void KdxFill(void *widget, const AG_Rect &r, const AG_Color *color);
void KdxFill(void *widget, int x, int y, int w, int h, const AG_Color *color);

// Both ends are drawn.
void KdxLineH(void *widget, int x1, int x2, int y, const AG_Color *color);
void KdxLineV(void *widget, int x, int y1, int y2, const AG_Color *color);

// One pixel wide, inside r.
void KdxFrame(void *widget, const AG_Rect &r, const AG_Color *color);
