#pragma once

#include "../agar.hpp"

// KDX title bar: close box, centred caption, zoom box. It also outlines the
// window. Use it as the first child of a window made with AG_WINDOW_NOTITLE.
struct KdxTitlebar {
	enum Box { NoBox, CloseBox, ZoomBox };

	AG_Widget wid;
	int caption; // surface, or -1
	Uint32 captionHash; // of the text the surface shows
	Box pressed;
	bool moving;
	int grabX, grabY; // the pointer on the screen when the move began
	int startX, startY; // the window then
};

void KdxTitlebarRegister();
KdxTitlebar *KdxTitlebarNew(AG_Window *window);
AG_Rect KdxTitlebarBoxRect(const KdxTitlebar *tb, KdxTitlebar::Box box);
