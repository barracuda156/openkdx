#include "kdx_draw.hpp"

void KdxFill(void *widget, int x, int y, int w, int h, const AG_Color *color)
{
	if (w <= 0 || h <= 0)
		return;
	const int more = (AGDRIVER_CLASS(AGWIDGET(widget)->drv)->flags & AG_DRIVER_OPENGL) ? 1 : 0;
	const AG_Rect r = {x, y, w + more, h + more};
	AG_DrawRect(widget, &r, color);
}

void KdxFill(void *widget, const AG_Rect &r, const AG_Color *color)
{
	KdxFill(widget, r.x, r.y, r.w, r.h, color);
}

void KdxLineH(void *widget, int x1, int x2, int y, const AG_Color *color)
{
	KdxFill(widget, x1, y, x2 - x1 + 1, 1, color);
}

void KdxLineV(void *widget, int x, int y1, int y2, const AG_Color *color)
{
	KdxFill(widget, x, y1, 1, y2 - y1 + 1, color);
}

void KdxFrame(void *widget, const AG_Rect &r, const AG_Color *color)
{
	KdxLineH(widget, r.x, r.x + r.w - 1, r.y, color);
	KdxLineH(widget, r.x, r.x + r.w - 1, r.y + r.h - 1, color);
	KdxLineV(widget, r.x, r.y + 1, r.y + r.h - 2, color);
	KdxLineV(widget, r.x + r.w - 1, r.y + 1, r.y + r.h - 2, color);
}
