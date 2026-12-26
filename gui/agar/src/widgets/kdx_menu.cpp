#include "kdx_menu.hpp"

#include "../window_geometry.hpp"

#include <algorithm>
#include <utility>

constexpr int kFrame = 1;
constexpr int kCheckWidth = 9;
constexpr int kMaxTextWidth = 360;
// How long after a click closed a menu its release may still reach the owner.
constexpr Uint32 kToggleMs = 1000;

namespace {

struct Row {
	int y = 0, h = 0;
	std::string text; // the label, shortened if too wide
	int surface = -1;
};

struct State {
	std::vector<KdxMenuItem> items;
	std::vector<Row> rows;
	int width = 0, height = 0;
	int textX = 0;
	int highlight = -1;
	bool pressedInside = false;
};

struct KdxMenu {
	AG_Widget wid;
	State *st;
};

AG_WidgetClass *menuClass;
// Made at the first pop-up and kept: under cocoa a focus event for a window
// may still be queued after Agar has freed it.
AG_Window *window;
KdxMenu *menu;
AG_Widget *owner; // while a menu is open
// Focus events queued before the menu opened must not close it.
bool hadFocus;
AG_Widget *dismissedBy;
Uint32 dismissedAt;
const std::vector<KdxMenuItem> noItems;

bool choosable(const KdxMenuItem &item)
{
	return !item.label.empty() && item.enabled;
}

void dropSurfaces(KdxMenu *m)
{
	for (Row &r : m->st->rows) {
		if (r.surface != -1)
			AG_WidgetUnmapSurface(m, r.surface);
		r.surface = -1;
	}
}

std::string fitted(const std::string &text, int width)
{
	int w, h;
	AG_TextSize(text.c_str(), &w, &h);
	if (w <= width)
		return text;
	std::string s = text;
	do {
		while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xc0) == 0x80)
			s.pop_back();
		if (!s.empty())
			s.pop_back();
		AG_TextSize((s + "...").c_str(), &w, &h);
	} while (!s.empty() && w > width);
	return s + "...";
}

void layout(KdxMenu *m, int minWidth)
{
	State &st = *m->st;
	const AG_Widget &w = m->wid;
	const bool checks = std::any_of(st.items.begin(), st.items.end(),
	                                [](const KdxMenuItem &i) { return i.checked; });
	const int rowHeight = AGWIDGET_FONT(m)->lineskip + w.spacingVert;
	st.textX = kFrame + w.paddingLeft + (checks ? kCheckWidth + w.spacingHoriz : 0);
	st.rows.assign(st.items.size(), Row());
	int textWidth = 0, y = kFrame + w.paddingTop;
	AG_PushTextState();
	AG_TextFont(AGWIDGET_FONT(m));
	for (std::size_t i = 0; i < st.items.size(); i++) {
		Row &r = st.rows[i];
		r.y = y;
		r.h = rowHeight;
		y += r.h;
		if (st.items[i].label.empty())
			continue;
		r.text = fitted(st.items[i].label, kMaxTextWidth);
		int tw, th;
		AG_TextSize(r.text.c_str(), &tw, &th);
		textWidth = std::max(textWidth, tw);
	}
	AG_PopTextState();
	st.width = std::max(minWidth, st.textX + textWidth + w.paddingRight + kFrame);
	st.height = y + w.paddingBottom + kFrame;
}

int choosableAt(const KdxMenu *m, int x, int y)
{
	if (x < kFrame || x >= m->wid.w - kFrame)
		return -1;
	const std::vector<Row> &rows = m->st->rows;
	for (std::size_t i = 0; i < rows.size(); i++)
		if (y >= rows[i].y && y < rows[i].y + rows[i].h)
			return choosable(m->st->items[i]) ? static_cast<int>(i) : -1;
	return -1;
}

void setHighlight(KdxMenu *m, int item)
{
	if (m->st->highlight == item)
		return;
	m->st->highlight = item;
	AG_Redraw(m);
}

void step(KdxMenu *m, int by)
{
	const std::vector<KdxMenuItem> &items = m->st->items;
	const int n = static_cast<int>(items.size());
	int i = m->st->highlight;
	if (i == -1)
		i = by > 0 ? -1 : n;
	for (i += by; i >= 0 && i < n; i += by) {
		if (choosable(items[i])) {
			setHighlight(m, i);
			return;
		}
	}
}

// In the coordinates of window positions.
AG_Rect onScreen(const AG_Widget *w)
{
	AG_Rect r = {w->rView.x1, w->rView.y1, w->w, w->h};
	if (AGDRIVER_MULTIPLE(w->drv)) {
		r.x += AGWIDGET(w->window)->x;
		r.y += AGWIDGET(w->window)->y;
	}
	return r;
}

bool pointerOver(AG_Widget *w)
{
	int x, y;
	pointerOnScreen(w->window, &x, &y);
	const AG_Rect r = onScreen(w);
	return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

bool buttonHeld(const AG_Widget *w)
{
	return (w->drv->mouse->btnState & (AG_MOUSE_LMASK | AG_MOUSE_MMASK | AG_MOUSE_RMASK)) != 0;
}

void closeMenu(bool refocus)
{
	if (owner == nullptr)
		return;
	AG_Window *ownerWindow = owner->window;
	owner = nullptr;
	// Agar refuses to focus other windows while a modal one exists, shown or not.
	window->flags &= ~AG_WINDOW_MODAL;
	AG_WindowHide(window);
	dropSurfaces(menu);
	menu->st->items.clear();
	menu->st->rows.clear();
	if (refocus && ownerWindow != nullptr && ownerWindow->visible)
		AG_WindowFocus(ownerWindow);
	AG_Driver *drv = AGWIDGET(window)->drv;
	if (AGDRIVER_SINGLE(drv))
		AGDRIVERSW(drv)->flags |= AG_DRIVER_SW_REDRAW;
}

// Closed by a click elsewhere or by the loss of the focus.
void dismiss()
{
	if (owner == nullptr)
		return;
	dismissedBy = pointerOver(owner) ? owner : nullptr;
	dismissedAt = AG_GetTicks();
	closeMenu(false);
}

void choose(int item)
{
	const std::function<void()> action = menu->st->items[item].action;
	closeMenu(true);
	if (action)
		action();
}

void drawCheck(KdxMenu *m, int x, int y, const AG_Color *c)
{
	for (int d = 0; d < 2; d++) {
		AG_DrawLine(m, x, y + 3 + d, x + 3, y + 6 + d, c);
		AG_DrawLine(m, x + 3, y + 6 + d, x + 8, y + 1 + d, c);
	}
}

void draw(void *obj)
{
	KdxMenu *m = static_cast<KdxMenu *>(obj);
	State &st = *m->st;
	const int w = m->wid.w;
	AG_DrawRect(m, &m->wid.r, &AG_WCOLOR(m, AG_BG_COLOR));
	AG_PushBlendingMode(m, AG_ALPHA_SRC, AG_ALPHA_ONE_MINUS_SRC);
	for (std::size_t i = 0; i < st.rows.size(); i++) {
		const KdxMenuItem &item = st.items[i];
		Row &r = st.rows[i];
		if (item.label.empty()) {
			const int y = r.y + r.h / 2 - 1, right = w - kFrame - 2;
			AG_DrawLineH(m, kFrame + 1, right, y, &AG_WCOLOR(m, AG_LOW_COLOR));
			AG_DrawLineH(m, kFrame + 1, right, y + 1, &AG_WCOLOR(m, AG_HIGH_COLOR));
			continue;
		}
		if (static_cast<int>(i) == st.highlight) {
			const AG_Rect bar = {kFrame, r.y, w - 2 * kFrame, r.h};
			AG_DrawRect(m, &bar, &AG_WCOLOR(m, AG_SELECTION_COLOR));
		}
		const AG_Color *color = item.enabled ? &AG_WCOLOR(m, AG_TEXT_COLOR)
		                                     : &AG_WCOLOR_DISABLED(m, AG_TEXT_COLOR);
		if (item.checked)
			drawCheck(m, kFrame + m->wid.paddingLeft, r.y + (r.h - 8) / 2, color);
		if (r.surface == -1) {
			AG_TextColor(color);
			if (AG_Surface *s = AG_TextRender(r.text.c_str()))
				r.surface = AG_WidgetMapSurface(m, s);
		}
		// At the top: labels with descenders are taller, and baselines stay level.
		if (r.surface != -1)
			AG_WidgetBlitSurface(m, r.surface, st.textX, r.y + m->wid.spacingVert / 2);
	}
	AG_PopBlendingMode(m);
	// Agar draws the right and bottom lines one pixel outside the rectangle.
	const AG_Rect frame = {0, 0, w - 1, m->wid.h - 1};
	AG_DrawRectOutline(m, &frame, &AG_WCOLOR(m, AG_LINE_COLOR));
}

void sizeRequest(void *obj, AG_SizeReq *r)
{
	const State &st = *static_cast<KdxMenu *>(obj)->st;
	r->w = st.width;
	r->h = st.height;
}

void mouseMotion(void *obj, int x, int y, int, int)
{
	KdxMenu *m = static_cast<KdxMenu *>(obj);
	setHighlight(m, choosableAt(m, x, y));
}

// Under single-window drivers this gets the clicks outside the menu as well.
void mouseButtonDown(void *obj, AG_MouseButton button, int x, int y)
{
	KdxMenu *m = static_cast<KdxMenu *>(obj);
	if (x < 0 || y < 0 || x >= m->wid.w || y >= m->wid.h) {
		dismiss();
		return;
	}
	if (button == AG_MOUSE_WHEELUP || button == AG_MOUSE_WHEELDOWN)
		return;
	m->st->pressedInside = true;
	mouseMotion(obj, x, y, 0, 0);
}

// Only a click that went down in the menu chooses, not the release of the one
// that opened it.
void mouseButtonUp(void *obj, AG_MouseButton button, int x, int y)
{
	KdxMenu *m = static_cast<KdxMenu *>(obj);
	if (button == AG_MOUSE_WHEELUP || button == AG_MOUSE_WHEELDOWN || !m->st->pressedInside)
		return;
	m->st->pressedInside = false;
	const int i = choosableAt(m, x, y);
	if (i != -1)
		choose(i);
}

void keyDown(void *obj, AG_KeySym key, AG_KeyMod, AG_Char)
{
	KdxMenu *m = static_cast<KdxMenu *>(obj);
	switch (key) {
	case AG_KEY_UP:
		step(m, -1);
		break;
	case AG_KEY_DOWN:
		step(m, 1);
		break;
	case AG_KEY_RETURN:
	case AG_KEY_KP_ENTER:
		if (m->st->highlight != -1)
			choose(m->st->highlight);
		break;
	case AG_KEY_ESCAPE:
		closeMenu(true);
		break;
	default:
		break;
	}
}

void init(void *obj)
{
	KdxMenu *m = static_cast<KdxMenu *>(obj);
	m->wid.flags |= AG_WIDGET_EXPAND | AG_WIDGET_FOCUSABLE | AG_WIDGET_USE_TEXT |
	                AG_WIDGET_UNFOCUSED_MOTION | AG_WIDGET_UNFOCUSED_BUTTONDOWN |
	                AG_WIDGET_UNFOCUSED_BUTTONUP;
	m->st = new State;
	AG_SetEvent(m, "font-changed", [](AG_Event *event) {
		dropSurfaces(static_cast<KdxMenu *>(AG_SELF()));
	}, nullptr);
}

void destroy(void *obj)
{
	KdxMenu *m = static_cast<KdxMenu *>(obj);
	delete m->st;
	if (m == menu) {
		menu = nullptr;
		window = nullptr;
		owner = nullptr;
	}
}

void makeMenuWindow()
{
	window = AG_WindowNew(AG_WINDOW_NOTITLE | AG_WINDOW_NOBORDERS | AG_WINDOW_NORESIZE |
	                      AG_WINDOW_NOMOVE | AG_WINDOW_NOBACKGROUND | AG_WINDOW_KEEPABOVE);
	if (window == nullptr)
		AG_FatalError(nullptr);
	AG_SetPadding(window, "0");
	// Agar posts this to modal windows when a click lands in another window.
	AG_SetEvent(window, "window-close", [](AG_Event *) { dismiss(); }, nullptr);
	AG_AddEvent(window, "window-gainfocus", [](AG_Event *) {
		if (owner != nullptr)
			hadFocus = true;
	}, nullptr);
	AG_AddEvent(window, "window-lostfocus", [](AG_Event *) {
		if (owner != nullptr && hadFocus)
			dismiss();
	}, nullptr);
	AG_AddEvent(window, "window-leave", [](AG_Event *) {
		if (menu != nullptr)
			setHighlight(menu, -1);
	}, nullptr);
	menu = static_cast<KdxMenu *>(AG_ObjectNew(window, nullptr, &menuClass->_inherit));
	AG_WidgetCompileStyle(window);
}

} // namespace

void KdxMenuRegister()
{
	AG_WidgetClass *c = static_cast<AG_WidgetClass *>(AG_CreateClass(
	    "AG_Widget:KdxMenu", sizeof(KdxMenu), sizeof(AG_WidgetClass), 1, 0));
	c->_inherit.ver.cid = 0x32000001; // see KdxTitlebarRegister()
	c->_inherit.init = init;
	c->_inherit.destroy = destroy;
	c->draw = draw;
	c->size_request = sizeRequest;
	c->mouse_button_down = mouseButtonDown;
	c->mouse_button_up = mouseButtonUp;
	c->mouse_motion = mouseMotion;
	c->key_down = keyDown;
	menuClass = c;
}

void KdxMenuPopup(void *widget, int x, int y, std::vector<KdxMenuItem> items)
{
	KdxMenuPopup(widget, x, y, std::move(items), 0);
}

void KdxMenuPopup(void *widget, int x, int y, std::vector<KdxMenuItem> items, int minWidth)
{
	AG_Widget *w = AGWIDGET(widget);
	// The click that closed this widget's menu, now released on it: a button
	// that opens a menu closes it the same way.
	const bool toggle = w == dismissedBy && !buttonHeld(w) &&
	                    AG_GetTicks() - dismissedAt < kToggleMs;
	dismissedBy = nullptr;
	closeMenu(false);
	if (toggle || items.empty())
		return;
	if (window == nullptr)
		makeMenuWindow();

	State &st = *menu->st;
	st.items = std::move(items);
	st.highlight = -1;
	st.pressedInside = false;
	layout(menu, minWidth);

	AG_Rect r = onScreen(w);
	r.x += x;
	r.y += y;
	r.w = st.width;
	r.h = st.height;
	const AG_Rect screen = usableScreen(w->window);
	r.x = std::max(screen.x, std::min(r.x, screen.x + screen.w - r.w));
	r.y = std::max(screen.y, std::min(r.y, screen.y + screen.h - r.h));
	AG_Driver *drv = AGWIDGET(window)->drv;
	if (AGDRIVER_MULTIPLE(drv) && (AGDRIVERMW(drv)->flags & AG_DRIVER_MW_OPEN))
		setWindowGeometry(window, r);
	else
		AG_WindowSetGeometryRect(window, &r, 0);

	// A click in a window that is not focused focuses it after the widget that
	// asked for the menu has seen the click (AG_Box does it), which would take
	// the focus from the menu. So the window gets it now, as the click would
	// give it anyway. Under multi-window drivers the modal flag makes Agar
	// refuse the later request.
	AG_Window *ownerWindow = w->window;
	if (ownerWindow->visible && !AG_WindowIsFocused(ownerWindow) &&
	    !(ownerWindow->flags & AG_WINDOW_DENYFOCUS)) {
		if (AGDRIVER_SINGLE(drv))
			AG_WM_CommitWindowFocus(ownerWindow);
		else
			AG_WindowRaise(ownerWindow);
	}
	owner = w;
	hadFocus = false;
	window->flags |= AG_WINDOW_MODAL;
	if (AGDRIVER_SINGLE(drv))
		AG_WindowRaise(window);
	AG_WindowShow(window);
	AG_WidgetFocus(menu);
	AG_Redraw(menu);
}

bool KdxMenuIsOpen()
{
	return owner != nullptr;
}

void KdxMenuClose()
{
	closeMenu(true);
}

const std::vector<KdxMenuItem> &KdxMenuItems()
{
	return owner != nullptr ? menu->st->items : noItems;
}

bool KdxMenuChoose(const std::string &label)
{
	if (owner == nullptr)
		return false;
	const std::vector<KdxMenuItem> &items = menu->st->items;
	for (std::size_t i = 0; i < items.size(); i++) {
		if (items[i].label == label && choosable(items[i])) {
			choose(static_cast<int>(i));
			return true;
		}
	}
	return false;
}

void *KdxMenuWidget()
{
	return owner != nullptr ? menu : nullptr;
}

bool KdxMenuItemRect(const std::string &label, AG_Rect *r)
{
	if (owner == nullptr)
		return false;
	const State &st = *menu->st;
	for (std::size_t i = 0; i < st.items.size(); i++) {
		if (st.items[i].label == label) {
			*r = {kFrame, st.rows[i].y, menu->wid.w - 2 * kFrame, st.rows[i].h};
			return true;
		}
	}
	return false;
}
