#include "kdx_titlebar.hpp"

#include <initializer_list>

constexpr int kBoxSize = 9;
constexpr int kBoxInset = 4;
constexpr int kOutline = 1; // the window outline covers the top row

static AG_Window *windowOf(const KdxTitlebar *tb)
{
	return tb->wid.window;
}

static bool canZoom(const KdxTitlebar *tb)
{
	return !(windowOf(tb)->flags & AG_WINDOW_NORESIZE);
}

AG_Rect KdxTitlebarBoxRect(const KdxTitlebar *tb, KdxTitlebar::Box box)
{
	AG_Rect r;
	r.x = box == KdxTitlebar::CloseBox ? kBoxInset : tb->wid.w - kBoxInset - kBoxSize;
	r.y = kOutline + (tb->wid.h - kOutline - kBoxSize) / 2;
	r.w = kBoxSize;
	r.h = kBoxSize;
	return r;
}

static KdxTitlebar::Box boxAt(const KdxTitlebar *tb, int x, int y)
{
	for (KdxTitlebar::Box box : {KdxTitlebar::CloseBox, KdxTitlebar::ZoomBox}) {
		const AG_Rect r = KdxTitlebarBoxRect(tb, box);
		if ((box != KdxTitlebar::ZoomBox || canZoom(tb)) && AG_RectInside(&r, x, y))
			return box;
	}
	return KdxTitlebar::NoBox;
}

static void init(void *obj)
{
	KdxTitlebar *tb = static_cast<KdxTitlebar *>(obj);
	tb->wid.flags |= AG_WIDGET_HFILL | AG_WIDGET_USE_TEXT | AG_WIDGET_UNFOCUSED_BUTTONUP |
	                 AG_WIDGET_UNFOCUSED_MOTION;
	tb->caption = -1;
	tb->pressed = KdxTitlebar::NoBox;
	tb->moving = false;
	tb->grabX = tb->grabY = 0;
	AG_SetEvent(tb, "font-changed", [](AG_Event *event) {
		KdxTitlebar *self = static_cast<KdxTitlebar *>(AG_SELF());
		if (self->caption != -1)
			AG_WidgetUnmapSurface(self, self->caption);
		self->caption = -1;
	}, nullptr);
}

static void sizeRequest(void *obj, AG_SizeReq *r)
{
	r->w = 4 * (kBoxInset + kBoxSize);
	r->h = AGWIDGET_FONT(obj)->lineskip + 4 + kOutline;
}

static void drawBox(KdxTitlebar *tb, KdxTitlebar::Box box)
{
	const AG_Rect r = KdxTitlebarBoxRect(tb, box);
	const AG_Color *face = &AG_WCOLOR(tb, AG_BG_COLOR);
	if (tb->pressed == box)
		AG_DrawBoxSunk(tb, &r, face);
	else
		AG_DrawBoxRaised(tb, &r, face);
	if (box == KdxTitlebar::ZoomBox)
		AG_DrawLineH(tb, r.x + 2, r.x + r.w - 3, r.y + r.h - 3, &AG_WCOLOR(tb, AG_LINE_COLOR));
}

static void draw(void *obj)
{
	KdxTitlebar *tb = static_cast<KdxTitlebar *>(obj);
	AG_Window *win = windowOf(tb);

	AG_DrawRect(tb, &tb->wid.r,
	            AG_WindowIsFocused(win) ? &AG_WCOLOR(tb, AG_FG_COLOR)
	                                    : &AG_WCOLOR_DISABLED(tb, AG_FG_COLOR));
	if (tb->caption == -1) {
		AG_TextColor(&AG_WCOLOR(tb, AG_TEXT_COLOR));
		if (AG_Surface *s = AG_TextRender(win->caption))
			tb->caption = AG_WidgetMapSurface(tb, s);
	}
	if (tb->caption != -1) {
		AG_PushBlendingMode(tb, AG_ALPHA_SRC, AG_ALPHA_ONE_MINUS_SRC);
		AG_WidgetBlitSurface(tb, tb->caption,
		                     (tb->wid.w - AGWIDGET_SURFACE(tb, tb->caption)->w) / 2,
		                     2 + kOutline);
		AG_PopBlendingMode(tb);
	}
	drawBox(tb, KdxTitlebar::CloseBox);
	if (canZoom(tb))
		drawBox(tb, KdxTitlebar::ZoomBox);
	// Agar draws the right and bottom lines one pixel outside the rectangle.
	const AG_Rect outline = {0, 0, AGWIDGET(win)->w - 1, AGWIDGET(win)->h - 1};
	AG_DrawRectOutline(win, &outline, &AG_WCOLOR(win, AG_LINE_COLOR));
}

static void mouseButtonDown(void *obj, AG_MouseButton button, int x, int y)
{
	KdxTitlebar *tb = static_cast<KdxTitlebar *>(obj);
	if (button != AG_MOUSE_LEFT)
		return;
	tb->pressed = boxAt(tb, x, y);
	tb->moving = tb->pressed == KdxTitlebar::NoBox;
	tb->grabX = x;
	tb->grabY = y;
	if (tb->moving && AGDRIVER_SINGLE(tb->wid.drv))
		AG_WM_MoveBegin(windowOf(tb));
	AG_Redraw(tb);
}

// Single-window drivers move the window themselves after AG_WM_MoveBegin().
static void mouseMotion(void *obj, int x, int y, int, int)
{
	KdxTitlebar *tb = static_cast<KdxTitlebar *>(obj);
	if (!tb->moving || AGDRIVER_SINGLE(tb->wid.drv))
		return;
	// The window follows, so the pointer is back at the grab point next time. A
	// zero move must not reach Agar: only the system's move notification resets
	// the coordinates that AG_WindowMove() changes.
	if (x != tb->grabX || y != tb->grabY)
		AG_WindowMove(windowOf(tb), x - tb->grabX, y - tb->grabY);
}

// Agar's framebuffer drivers clear only part of the desktop that a moved or
// restored window used to cover.
static void repaintDesktop(AG_Driver *drv)
{
	if (!AGDRIVER_SINGLE(drv) || AGDRIVER_CLASS(drv)->type != AG_FRAMEBUFFER)
		return;
	AG_DriverSw *dsw = AGDRIVERSW(drv);
	const AG_Rect r = {0, 0, static_cast<int>(dsw->w), static_cast<int>(dsw->h)};
	AGDRIVER_CLASS(drv)->fillRect(drv, &r, &dsw->bgColor);
	dsw->flags |= AG_DRIVER_SW_REDRAW;
}

static void mouseButtonUp(void *obj, AG_MouseButton button, int x, int y)
{
	KdxTitlebar *tb = static_cast<KdxTitlebar *>(obj);
	if (button != AG_MOUSE_LEFT)
		return;
	if (tb->moving)
		repaintDesktop(tb->wid.drv);
	tb->moving = false;
	const KdxTitlebar::Box pressed = tb->pressed;
	tb->pressed = KdxTitlebar::NoBox;
	AG_Redraw(tb);
	if (pressed == KdxTitlebar::NoBox || pressed != boxAt(tb, x, y))
		return;

	AG_Window *win = windowOf(tb);
	if (pressed == KdxTitlebar::CloseBox) {
		AG_PostEvent(win, "window-close", nullptr);
	} else if (win->flags & AG_WINDOW_MAXIMIZED) {
		AG_WindowUnmaximize(win);
		repaintDesktop(tb->wid.drv);
	} else {
		AG_WindowMaximize(win);
	}
}

static AG_WidgetClass *titlebarClass;

void KdxTitlebarRegister()
{
	AG_WidgetClass *c = static_cast<AG_WidgetClass *>(AG_CreateClass(
	    "AG_Widget:KdxTitlebar", sizeof(KdxTitlebar), sizeof(AG_WidgetClass), 1, 0));
	// Agar tells widgets by the high byte of the class ID; its own end at 0x30.
	c->_inherit.ver.cid = 0x34000001;
	c->_inherit.init = init;
	c->draw = draw;
	c->size_request = sizeRequest;
	c->mouse_button_down = mouseButtonDown;
	c->mouse_button_up = mouseButtonUp;
	c->mouse_motion = mouseMotion;
	titlebarClass = c;
}

KdxTitlebar *KdxTitlebarNew(AG_Window *window)
{
	KdxTitlebar *tb = static_cast<KdxTitlebar *>(
	    AG_ObjectNew(window, nullptr, &titlebarClass->_inherit));
	// Agar redraws a window on focus changes only if a widget in it asks for it.
	for (const char *change : {"window-gainfocus", "window-lostfocus"})
		AG_AddEvent(window, change,
		            [](AG_Event *event) { AG_Redraw(AG_PTR(1)); }, "%p", tb);
	return tb;
}
