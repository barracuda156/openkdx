#include "kdx_list.hpp"

#include <algorithm>
#include <utility>

constexpr int kFrame = 1;
constexpr int kBarWidth = 14;
constexpr int kTextInset = 3;
constexpr int kWheelRows = 3;
constexpr int kPreferredRows = 7;

struct KdxList::State {
	struct Column {
		std::string title;
		int width;
		int x = 0, w = 0; // after layout
		int surface = -1;
	};
	struct RenderedRow {
		int row = -1;
		bool selected = false;
		std::vector<int> surfaces;
	};

	std::vector<Column> columns;
	std::vector<KdxListRow> rows;
	std::vector<RenderedRow> rendered; // row n is cached in slot n % size
	int selected = -1;
	int rowHeight = 1;
	int lastClickRow = -1;
	Uint32 lastClickTime = 0;
};

static int headerHeight(const KdxList *l)
{
	return l->state->rowHeight + 1; // with the line below
}

AG_Rect KdxListRowRect(const KdxList *l, int row)
{
	AG_Rect r;
	r.x = kFrame;
	r.y = kFrame + headerHeight(l) + (row - l->offset) * l->state->rowHeight;
	r.w = l->wid.w - 2 * kFrame - kBarWidth;
	r.h = l->state->rowHeight;
	return r;
}

static void dropSurface(KdxList *l, int &surface)
{
	if (surface != -1)
		AG_WidgetUnmapSurface(l, surface);
	surface = -1;
}

static void dropRow(KdxList *l, KdxList::State::RenderedRow &r)
{
	for (int &s : r.surfaces)
		dropSurface(l, s);
	r.row = -1;
}

static void dropRendered(KdxList *l)
{
	for (auto &r : l->state->rendered)
		dropRow(l, r);
	for (auto &c : l->state->columns)
		dropSurface(l, c.surface);
}

// The first line of the text, shortened to the width.
static std::string fitted(const std::string &text, int width)
{
	const std::string s = text.substr(0, text.find('\n'));
	const auto fits = [width](const std::string &candidate) {
		int w, h;
		AG_TextSize(candidate.c_str(), &w, &h);
		return w <= width;
	};
	const auto insideChar = [&s](std::size_t i) { return (s[i] & 0xc0) == 0x80; };
	if (fits(s))
		return s;

	std::size_t good = 0, bad = s.size();
	while (bad - good > 1) {
		std::size_t mid = good + (bad - good) / 2;
		while (mid > good && insideChar(mid))
			mid--;
		if (mid == good) {
			for (mid = good + 1; mid < bad && insideChar(mid);)
				mid++;
			if (mid == bad)
				break;
		}
		(fits(s.substr(0, mid) + "...") ? good : bad) = mid;
	}
	return s.substr(0, good) + "...";
}

static int renderText(KdxList *l, const std::string &text, int width, const AG_Color *color)
{
	if (text.empty() || width <= 0)
		return -1;
	AG_TextColor(color);
	AG_Surface *s = AG_TextRender(fitted(text, width).c_str());
	return s != nullptr ? AG_WidgetMapSurface(l, s) : -1;
}

static void drawHeader(KdxList *l)
{
	const int bottom = kFrame + l->state->rowHeight;
	const AG_Rect r = {kFrame, kFrame, l->wid.w - 2 * kFrame, l->state->rowHeight};
	AG_DrawRect(l, &r, &AG_WCOLOR(l, AG_FG_COLOR));
	AG_DrawLineH(l, 0, l->wid.w - 1, bottom, &AG_WCOLOR(l, AG_LINE_COLOR));
	for (auto &c : l->state->columns) {
		if (c.surface == -1)
			c.surface = renderText(l, c.title, c.w - 2 * kTextInset,
			                       &AG_WCOLOR(l, AG_TEXT_COLOR));
		if (c.surface != -1)
			AG_WidgetBlitSurface(l, c.surface, c.x + kTextInset, kFrame + 2);
	}
}

static void drawRow(KdxList *l, int row)
{
	KdxList::State &st = *l->state;
	const bool selected = row == st.selected;
	const AG_Rect r = KdxListRowRect(l, row);
	if (selected)
		AG_DrawRect(l, &r, &AG_WCOLOR(l, AG_SELECTION_COLOR));

	auto &cached = st.rendered[row % st.rendered.size()];
	if (cached.row != row || cached.selected != selected) {
		dropRow(l, cached);
		cached.row = row;
		cached.selected = selected;
		cached.surfaces.assign(st.columns.size(), -1);
		const AG_Color *color = &AG_WCOLOR(l, selected ? AG_LOW_COLOR : AG_TEXT_COLOR);
		const std::size_t cells = std::min(st.columns.size(), st.rows[row].size());
		for (std::size_t i = 0; i < cells; i++)
			cached.surfaces[i] = renderText(l, st.rows[row][i],
			                                st.columns[i].w - 2 * kTextInset, color);
	}
	for (std::size_t i = 0; i < cached.surfaces.size(); i++)
		if (cached.surfaces[i] != -1)
			AG_WidgetBlitSurface(l, cached.surfaces[i], st.columns[i].x + kTextInset, r.y + 2);
}

static void draw(void *obj)
{
	KdxList *l = static_cast<KdxList *>(obj);
	AG_DrawRect(l, &l->wid.r, &AG_WCOLOR(l, AG_BG_COLOR));

	AG_PushBlendingMode(l, AG_ALPHA_SRC, AG_ALPHA_ONE_MINUS_SRC);
	drawHeader(l);
	const int end = std::min(l->offset + l->visibleRows, l->rowCount);
	for (int row = l->offset; row < end; row++)
		drawRow(l, row);
	AG_PopBlendingMode(l);

	// Agar draws the right and bottom lines one pixel outside the rectangle.
	const AG_Rect frame = {0, 0, l->wid.w - 1, l->wid.h - 1};
	AG_DrawRectOutline(l, &frame, &AG_WCOLOR(l, AG_LINE_COLOR));
	AG_WidgetDraw(l->bar);
}

static void clampOffset(KdxList *l)
{
	l->offset = std::max(0, std::min(l->offset, l->rowCount - l->visibleRows));
}

// Call when the number of rows or the height changes. With "visible" at 0
// Agar draws a square thumb, which long lists need to stay usable.
static void updateRange(KdxList *l)
{
	const int track = l->wid.h - 2 * kFrame - 2 * kBarWidth;
	const bool tooSmall =
	    l->rowCount > l->visibleRows &&
	    static_cast<long long>(track) * l->visibleRows / l->rowCount < kBarWidth;
	l->barMax = tooSmall ? l->rowCount - l->visibleRows : l->rowCount;
	l->barVisible = tooSmall ? 0 : l->visibleRows;
	clampOffset(l);
}

static void sizeRequest(void *obj, AG_SizeReq *r)
{
	const KdxList *l = static_cast<const KdxList *>(obj);
	const int rowHeight = AGWIDGET_FONT(l)->lineskip + 4;
	r->w = 2 * kFrame + kBarWidth;
	for (const auto &c : l->state->columns)
		r->w += c.width > 0 ? c.width : 40;
	r->h = 2 * kFrame + 1 + (1 + kPreferredRows) * rowHeight;
}

static int sizeAllocate(void *obj, const AG_SizeAlloc *a)
{
	KdxList *l = static_cast<KdxList *>(obj);
	KdxList::State &st = *l->state;
	if (a->w <= 2 * kFrame + kBarWidth || a->h <= 2 * kFrame)
		return -1;
	dropRendered(l);

	st.rowHeight = AGWIDGET_FONT(l)->lineskip + 4;
	const int rowSpace = a->h - 2 * kFrame - headerHeight(l);
	l->visibleRows = std::max(0, rowSpace / st.rowHeight);
	st.rendered.assign(std::max(1, l->visibleRows), {});
	l->wid.h = a->h;
	updateRange(l);

	int x = kFrame, spare = a->w - 2 * kFrame - kBarWidth;
	for (const auto &c : st.columns)
		spare -= c.width;
	for (auto &c : st.columns) {
		c.x = x;
		c.w = c.width > 0 ? c.width : std::max(0, spare);
		x += c.w;
	}

	AG_SizeAlloc bar;
	bar.x = a->w - kFrame - kBarWidth;
	bar.y = kFrame;
	bar.w = kBarWidth;
	bar.h = a->h - 2 * kFrame;
	AG_WidgetSizeAlloc(l->bar, &bar);
	return 0;
}

static void scrollIntoView(KdxList *l, int row)
{
	if (row < l->offset)
		l->offset = row;
	else if (row >= l->offset + l->visibleRows)
		l->offset = row - l->visibleRows + 1;
	clampOffset(l);
}

static void selectByUser(KdxList *l, int row)
{
	if (row == l->state->selected)
		return;
	KdxListSelect(l, row);
	AG_PostEvent(l, "list-selected", "%i", row);
}

static void mouseButtonDown(void *obj, AG_MouseButton button, int x, int y)
{
	KdxList *l = static_cast<KdxList *>(obj);
	KdxList::State &st = *l->state;
	if (button == AG_MOUSE_WHEELUP || button == AG_MOUSE_WHEELDOWN) {
		l->offset += button == AG_MOUSE_WHEELUP ? -kWheelRows : kWheelRows;
		clampOffset(l);
		AG_Redraw(l);
		return;
	}
	if (button != AG_MOUSE_LEFT || x >= l->wid.w - kFrame - kBarWidth)
		return;
	AG_WidgetFocus(l);

	const int rowsTop = kFrame + headerHeight(l);
	if (y < rowsTop)
		return;
	const int visible = (y - rowsTop) / st.rowHeight;
	const int row = l->offset + visible;
	if (visible >= l->visibleRows || row >= l->rowCount) {
		selectByUser(l, -1);
		return;
	}
	const Uint32 now = AG_GetTicks();
	const bool isDouble = row == st.lastClickRow &&
	                      now - st.lastClickTime < static_cast<Uint32>(agMouseDblclickDelay);
	st.lastClickRow = isDouble ? -1 : row;
	st.lastClickTime = now;
	selectByUser(l, row);
	if (isDouble)
		AG_PostEvent(l, "list-activated", "%i", row);
}

static void keyDown(void *obj, AG_KeySym key, AG_KeyMod, AG_Char)
{
	KdxList *l = static_cast<KdxList *>(obj);
	const int selected = l->state->selected;
	const int page = std::max(1, l->visibleRows - 1);
	int row = selected;
	switch (key) {
	case AG_KEY_UP:       row = selected - 1; break;
	case AG_KEY_DOWN:     row = selected + 1; break;
	case AG_KEY_PAGEUP:   row = selected - page; break;
	case AG_KEY_PAGEDOWN: row = selected + page; break;
	case AG_KEY_HOME:     row = 0; break;
	case AG_KEY_END:      row = l->rowCount - 1; break;
	case AG_KEY_RETURN:
	case AG_KEY_KP_ENTER:
		if (selected != -1)
			AG_PostEvent(l, "list-activated", "%i", selected);
		return;
	default:
		return;
	}
	if (l->rowCount > 0)
		selectByUser(l, std::max(0, std::min(row, l->rowCount - 1)));
}

static void init(void *obj)
{
	KdxList *l = static_cast<KdxList *>(obj);
	l->wid.flags |= AG_WIDGET_EXPAND | AG_WIDGET_FOCUSABLE | AG_WIDGET_USE_TEXT;
	l->rowCount = l->visibleRows = l->offset = 0;
	l->barMax = l->barVisible = 0;
	l->state = new KdxList::State;
	l->bar = AG_ScrollbarNew(l, AG_SCROLLBAR_VERT, AG_SCROLLBAR_EXCL);
	// With focus on the scrollbar Agar takes the list for focused as well, and a
	// click on a row would not bring the keys back.
	l->bar->wid.flags &= ~AG_WIDGET_FOCUSABLE;
	AG_SetInt(l->bar, "min", 0);
	AG_BindInt(l->bar, "max", &l->barMax);
	AG_BindInt(l->bar, "visible", &l->barVisible);
	AG_BindInt(l->bar, "value", &l->offset);
	AG_SetEvent(l, "font-changed", [](AG_Event *event) {
		dropRendered(static_cast<KdxList *>(AG_SELF()));
	}, nullptr);
}

static void destroy(void *obj)
{
	delete static_cast<KdxList *>(obj)->state;
}

static AG_WidgetClass *listClass;

void KdxListRegister()
{
	AG_WidgetClass *c = static_cast<AG_WidgetClass *>(AG_CreateClass(
	    "AG_Widget:KdxList", sizeof(KdxList), sizeof(AG_WidgetClass), 1, 0));
	c->_inherit.ver.cid = 0x35000001; // see KdxTitlebarRegister()
	c->_inherit.init = init;
	c->_inherit.destroy = destroy;
	c->draw = draw;
	c->size_request = sizeRequest;
	c->size_allocate = sizeAllocate;
	c->mouse_button_down = mouseButtonDown;
	c->key_down = keyDown;
	listClass = c;
}

KdxList *KdxListNew(void *parent)
{
	return static_cast<KdxList *>(AG_ObjectNew(parent, nullptr, &listClass->_inherit));
}

void KdxListAddColumn(KdxList *l, const char *title, int width)
{
	KdxList::State::Column c;
	c.title = title;
	c.width = width;
	l->state->columns.push_back(std::move(c));
}

void KdxListSetRows(KdxList *l, std::vector<KdxListRow> rows)
{
	for (auto &r : l->state->rendered)
		dropRow(l, r);
	l->state->rows = std::move(rows);
	l->state->selected = -1;
	l->state->lastClickRow = -1;
	l->rowCount = static_cast<int>(l->state->rows.size());
	updateRange(l);
	AG_Redraw(l);
}

void KdxListSelect(KdxList *l, int row)
{
	l->state->selected = row >= 0 && row < l->rowCount ? row : -1;
	if (l->state->selected != -1)
		scrollIntoView(l, row);
	AG_Redraw(l);
}

int KdxListSelected(const KdxList *l)
{
	return l->state->selected;
}

void KdxListScrollTo(KdxList *l, int row)
{
	l->offset = row;
	clampOffset(l);
	AG_Redraw(l);
}
