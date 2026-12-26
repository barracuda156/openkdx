#include "window_geometry.hpp"

#ifdef __APPLE__
#include "platform/cocoa_app.h"
#endif

#include <cstring>

#ifdef __APPLE__
static bool isCocoa(AG_Window *win)
{
	return std::strcmp(AGDRIVER_CLASS(AGWIDGET(win)->drv)->name, "cocoa") == 0;
}
#endif

void setWindowGeometry(AG_Window *win, const AG_Rect &r)
{
#ifdef __APPLE__
	if (isCocoa(win)) {
		KdxCocoaSetGeometry(win, &r);
		return;
	}
#endif
	AG_WindowSetGeometryRect(win, &r, 0);
	repaintDesktop(AGWIDGET(win)->drv);
}

static AG_Rect usableScreen(AG_Window *win)
{
	AG_Rect r{};
#ifdef __APPLE__
	if (isCocoa(win) && KdxCocoaUsableScreen(win, &r) == 0)
		return r;
#endif
	Uint w = 0, h = 0;
	AG_GetDisplaySize(AGWIDGET(win)->drv, &w, &h);
	r.w = static_cast<int>(w);
	r.h = static_cast<int>(h);
	return r;
}

void toggleZoom(AG_Window *win)
{
	if (win->flags & AG_WINDOW_MAXIMIZED) {
		setWindowGeometry(win, win->rSaved);
	} else {
		AG_WindowSaveGeometry(win);
		setWindowGeometry(win, usableScreen(win));
	}
	win->flags ^= AG_WINDOW_MAXIMIZED;
}

void pointerOnScreen(AG_Window *win, int *x, int *y)
{
#ifdef __APPLE__
	if (isCocoa(win)) {
		KdxCocoaPointer(x, y);
		return;
	}
#endif
	const AG_Driver *drv = AGWIDGET(win)->drv;
	*x = drv->mouse->x;
	*y = drv->mouse->y;
	if (AGDRIVER_MULTIPLE(drv)) {
		*x += AGWIDGET(win)->x;
		*y += AGWIDGET(win)->y;
	}
}

void repaintDesktop(AG_Driver *drv)
{
	if (!AGDRIVER_SINGLE(drv) || AGDRIVER_CLASS(drv)->type != AG_FRAMEBUFFER)
		return;
	AG_DriverSw *dsw = AGDRIVERSW(drv);
	const AG_Rect r = {0, 0, static_cast<int>(dsw->w), static_cast<int>(dsw->h)};
	AGDRIVER_CLASS(drv)->fillRect(drv, &r, &dsw->bgColor);
	dsw->flags |= AG_DRIVER_SW_REDRAW;
}
