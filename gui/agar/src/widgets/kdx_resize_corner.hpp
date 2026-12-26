#pragma once

#include "../agar.hpp"

// Bottom margin of a window, with a corner on the right that resizes it. Use it
// as the last child of the window.
struct KdxResizeCorner {
	AG_Widget wid;
	bool active;
	int grabX, grabY;   // pointer on the screen when the drag began
	int startW, startH; // window size at that time
};

void KdxResizeCornerRegister();
KdxResizeCorner *KdxResizeCornerNew(AG_Window *window);
