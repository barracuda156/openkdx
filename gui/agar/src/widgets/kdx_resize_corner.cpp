#include "kdx_resize_corner.hpp"

#include "../window_geometry.hpp"
#include "kdx_draw.hpp"

#include <algorithm>

constexpr int kHeight = 7;
constexpr int kOutline = 1; // around the window, outside this widget
constexpr int kGrabWidth = 16;
constexpr int kGrabHeight = 12; // as much as window contents leave free

static void init(void *obj)
{
	KdxResizeCorner *c = static_cast<KdxResizeCorner *>(obj);
	c->wid.flags |= AG_WIDGET_HFILL | AG_WIDGET_UNFOCUSED_BUTTONDOWN |
	                AG_WIDGET_UNFOCUSED_BUTTONUP | AG_WIDGET_UNFOCUSED_MOTION;
	c->active = false;
	c->grabX = c->grabY = c->startW = c->startH = 0;
}

static void sizeRequest(void *, AG_SizeReq *r)
{
	r->w = kGrabWidth;
	r->h = kHeight;
}

static void draw(void *obj)
{
	KdxResizeCorner *c = static_cast<KdxResizeCorner *>(obj);
	KdxFill(c, c->wid.r, &AG_WCOLOR(c, AG_BG_COLOR));
	const int right = c->wid.w - 2, bottom = c->wid.h - 2;
	for (int size : {2, 5, 8})
		AG_DrawLine(c, right - size, bottom, right, bottom - size,
		            &AG_WCOLOR(c, AG_LINE_COLOR));
}

// Gets every click in the window, also those outside the widget.
static void mouseButtonDown(void *obj, AG_MouseButton button, int x, int y)
{
	KdxResizeCorner *c = static_cast<KdxResizeCorner *>(obj);
	const int right = c->wid.w + kOutline, bottom = c->wid.h + kOutline;
	if (button != AG_MOUSE_LEFT || x < right - kGrabWidth || x >= right ||
	    y < bottom - kGrabHeight || y >= bottom)
		return;
	AG_Window *win = c->wid.window;
	AG_WindowFocus(win);
	c->active = true;
	c->startW = AGWIDGET(win)->w;
	c->startH = AGWIDGET(win)->h;
	pointerOnScreen(win, &c->grabX, &c->grabY);
}

static void mouseMotion(void *obj, int, int, int, int)
{
	KdxResizeCorner *c = static_cast<KdxResizeCorner *>(obj);
	if (!c->active)
		return;
	AG_Window *win = c->wid.window;
	const AG_Widget *w = AGWIDGET(win);
	int x, y;
	pointerOnScreen(win, &x, &y);
	AG_Rect r;
	r.x = w->x;
	r.y = w->y;
	r.w = std::max(c->startW + x - c->grabX, win->wMin + w->paddingLeft + w->paddingRight);
	r.h = std::max(c->startH + y - c->grabY, win->hMin + w->paddingTop + w->paddingBottom);
	if (r.w == w->w && r.h == w->h)
		return;
	win->flags &= ~AG_WINDOW_MAXIMIZED;
	setWindowGeometry(win, r);
}

static void mouseButtonUp(void *obj, AG_MouseButton button, int, int)
{
	if (button == AG_MOUSE_LEFT)
		static_cast<KdxResizeCorner *>(obj)->active = false;
}

static AG_WidgetClass *cornerClass;

void KdxResizeCornerRegister()
{
	AG_WidgetClass *c = static_cast<AG_WidgetClass *>(AG_CreateClass(
	    "AG_Widget:KdxResizeCorner", sizeof(KdxResizeCorner), sizeof(AG_WidgetClass), 1, 0));
	c->_inherit.ver.cid = 0x33000001; // see KdxTitlebarRegister()
	c->_inherit.init = init;
	c->draw = draw;
	c->size_request = sizeRequest;
	c->mouse_button_down = mouseButtonDown;
	c->mouse_button_up = mouseButtonUp;
	c->mouse_motion = mouseMotion;
	cornerClass = c;
}

KdxResizeCorner *KdxResizeCornerNew(AG_Window *window)
{
	return static_cast<KdxResizeCorner *>(
	    AG_ObjectNew(window, nullptr, &cornerClass->_inherit));
}
