#include "kdx_titlebar.hpp"

#include "../window_geometry.hpp"
#include "kdx_draw.hpp"

#include <algorithm>
#include <initializer_list>
#include <utility>

constexpr int kBoxSize = 14;
constexpr int kBoxInset = 4;
constexpr int kGlyphSize = kBoxSize - 4; // inside the bevel and a margin of one pixel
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
	tb->captionHash = 0;
	tb->pressed = KdxTitlebar::NoBox;
	tb->moving = false;
	tb->grabX = tb->grabY = tb->startX = tb->startY = 0;
	AG_SetEvent(tb, "font-changed", [](AG_Event *event) {
		KdxTitlebar *self = static_cast<KdxTitlebar *>(AG_SELF());
		if (self->caption != -1)
			AG_WidgetUnmapSurface(self, self->caption);
		self->caption = -1;
	}, nullptr);
}

static Uint32 hashOf(const char *text)
{
	Uint32 h = 2166136261u;
	for (; *text != '\0'; text++)
		h = (h ^ static_cast<unsigned char>(*text)) * 16777619u;
	return h;
}

static void sizeRequest(void *obj, AG_SizeReq *r)
{
	r->w = 4 * (kBoxInset + kBoxSize);
	r->h = AGWIDGET_FONT(obj)->lineskip + 4 + kOutline;
}

// A cross in the close box, a plus in the zoom box, in whole pixels to stay sharp.
static void drawGlyph(KdxTitlebar *tb, const AG_Rect &box, KdxTitlebar::Box which)
{
	const int n = kGlyphSize, x0 = box.x + 2, y0 = box.y + 2;
	const AG_Color *color = &AG_WCOLOR(tb, AG_TEXT_COLOR);
	const auto fill = [&](int x, int y, int w, int h) {
		KdxFill(tb, x0 + x, y0 + y, w, h, color);
	};
	if (which == KdxTitlebar::ZoomBox) {
		fill(n / 2 - 1, 0, 2, n);
		fill(0, n / 2 - 1, n, 2);
		return;
	}
	for (int row = 0; row < n; row++) {
		int a1 = std::max(row - 1, 0), a2 = std::min(row + 1, n - 1);
		int b1 = std::max(n - 2 - row, 0), b2 = std::min(n - row, n - 1);
		if (a1 > b1) {
			std::swap(a1, b1);
			std::swap(a2, b2);
		}
		if (b1 <= a2 + 1) {
			fill(a1, row, std::max(a2, b2) - a1 + 1, 1);
		} else {
			fill(a1, row, a2 - a1 + 1, 1);
			fill(b1, row, b2 - b1 + 1, 1);
		}
	}
}

static void drawBox(KdxTitlebar *tb, KdxTitlebar::Box box)
{
	const AG_Rect r = KdxTitlebarBoxRect(tb, box);
	const AG_Color *face = &AG_WCOLOR(tb, AG_BG_COLOR);
	if (tb->pressed == box)
		AG_DrawBoxSunk(tb, &r, face);
	else
		AG_DrawBoxRaised(tb, &r, face);
	drawGlyph(tb, r, box);
}

static void draw(void *obj)
{
	KdxTitlebar *tb = static_cast<KdxTitlebar *>(obj);
	AG_Window *win = windowOf(tb);

	KdxFill(tb, tb->wid.r,
	        AG_WindowIsFocused(win) ? &AG_WCOLOR(tb, AG_FG_COLOR)
	                                : &AG_WCOLOR_DISABLED(tb, AG_FG_COLOR));
	const Uint32 hash = hashOf(win->caption);
	if (tb->caption != -1 && tb->captionHash != hash) {
		AG_WidgetUnmapSurface(tb, tb->caption);
		tb->caption = -1;
	}
	if (tb->caption == -1) {
		AG_TextColor(&AG_WCOLOR(tb, AG_TEXT_COLOR));
		if (AG_Surface *s = AG_TextRender(win->caption))
			tb->caption = AG_WidgetMapSurface(tb, s);
		tb->captionHash = hash;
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
	const AG_Rect outline = {0, 0, AGWIDGET(win)->w, AGWIDGET(win)->h};
	KdxFrame(win, outline, &AG_WCOLOR(win, AG_LINE_COLOR));
}

static void mouseButtonDown(void *obj, AG_MouseButton button, int x, int y)
{
	KdxTitlebar *tb = static_cast<KdxTitlebar *>(obj);
	if (button != AG_MOUSE_LEFT)
		return;
	tb->pressed = boxAt(tb, x, y);
	tb->moving = tb->pressed == KdxTitlebar::NoBox;
	AG_Window *win = windowOf(tb);
	if (tb->moving && AGDRIVER_SINGLE(tb->wid.drv)) {
		AG_WM_MoveBegin(win);
	} else if (tb->moving) {
		pointerOnScreen(win, &tb->grabX, &tb->grabY);
		tb->startX = AGWIDGET(win)->x;
		tb->startY = AGWIDGET(win)->y;
	}
	AG_Redraw(tb);
}

// Single-window drivers move the window themselves after AG_WM_MoveBegin().
// The others get a place on the screen worked out from where the pointer is
// now: a position inside the window is stale once the window has moved, and
// several motion events can wait in the queue.
static void mouseMotion(void *obj, int, int, int, int)
{
	KdxTitlebar *tb = static_cast<KdxTitlebar *>(obj);
	if (!tb->moving || AGDRIVER_SINGLE(tb->wid.drv))
		return;
	AG_Window *win = windowOf(tb);
	int x, y;
	pointerOnScreen(win, &x, &y);
	moveWindowTo(win, tb->startX + x - tb->grabX, tb->startY + y - tb->grabY);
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
	if (pressed == KdxTitlebar::CloseBox)
		AG_PostEvent(win, "window-close", nullptr);
	else
		toggleZoom(win);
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
