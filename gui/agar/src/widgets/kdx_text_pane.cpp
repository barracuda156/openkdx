#include "kdx_text_pane.hpp"

#include <algorithm>
#include <vector>

constexpr int kFrame = 1;
constexpr int kBarWidth = 14;
constexpr int kPadX = 4, kPadY = 3;
constexpr int kWheelLines = 3;
constexpr int kTabWidth = 8;

struct KdxTextPane::State {
	int columns, rows;              // asked for
	std::vector<std::string> paras; // the text without control characters
	std::vector<std::string> lines; // wrapped at wrapColumns
	std::vector<int> surfaces;      // per line, or -1
	int wrapColumns = 0;
	int advance = 1, lineHeight = 1;
	int barMax = 0, barVisible = 0;
};

static std::vector<std::size_t> charStarts(const std::string &s)
{
	std::vector<std::size_t> starts;
	for (std::size_t i = 0; i < s.size(); i++)
		if ((static_cast<unsigned char>(s[i]) & 0xc0) != 0x80)
			starts.push_back(i);
	return starts;
}

static std::string cleaned(const std::string &line)
{
	std::string out;
	int column = 0;
	for (std::size_t i = 0; i < line.size(); i++) {
		const unsigned char c = static_cast<unsigned char>(line[i]);
		if (c == '\t') {
			do
				out += ' ';
			while (++column % kTabWidth != 0);
			continue;
		}
		out += c < 0x20 || c == 0x7f ? ' ' : static_cast<char>(c);
		if ((c & 0xc0) != 0x80)
			column++;
	}
	return out;
}

static void wrap(const std::string &p, int columns, std::vector<std::string> &out)
{
	const std::vector<std::size_t> starts = charStarts(p);
	const std::size_t n = starts.size(), width = static_cast<std::size_t>(columns);
	const auto part = [&](std::size_t from, std::size_t to) {
		const std::size_t end = to < n ? starts[to] : p.size();
		return p.substr(starts[from], end - starts[from]);
	};
	std::size_t i = 0;
	for (; n - i > width; ) {
		std::size_t space = 0;
		for (std::size_t k = i + width; k > i + width / 2; k--) {
			if (p[starts[k]] == ' ') {
				space = k;
				break;
			}
		}
		if (space != 0) {
			out.push_back(part(i, space));
			i = space + 1;
		} else {
			out.push_back(part(i, i + width));
			i += width;
		}
	}
	out.push_back(n > i ? part(i, n) : std::string());
}

static void dropSurfaces(KdxTextPane *t)
{
	for (int &s : t->state->surfaces) {
		if (s != -1)
			AG_WidgetUnmapSurface(t, s);
		s = -1;
	}
}

static void clampOffset(KdxTextPane *t)
{
	t->offset = std::max(0, std::min(t->offset, t->lineCount - t->visibleLines));
}

static void rewrap(KdxTextPane *t, int columns)
{
	KdxTextPane::State &st = *t->state;
	dropSurfaces(t);
	st.wrapColumns = std::max(1, columns);
	st.lines.clear();
	for (const std::string &p : st.paras)
		wrap(p, st.wrapColumns, st.lines);
	while (!st.lines.empty() && st.lines.back().empty())
		st.lines.pop_back();
	st.surfaces.assign(st.lines.size(), -1);
	t->lineCount = static_cast<int>(st.lines.size());
	st.barMax = t->lineCount;
	clampOffset(t);
}

static void measure(KdxTextPane *t)
{
	AG_Font *font = AGWIDGET_FONT(t);
	int w = 0, h = 0;
	AG_PushTextState();
	AG_TextFont(font);
	AG_TextSize("0123456789", &w, &h);
	AG_PopTextState();
	t->state->advance = std::max(1, w / 10);
	t->state->lineHeight = std::max(1, font->lineskip);
}

static void sizeRequest(void *obj, AG_SizeReq *r)
{
	KdxTextPane *t = static_cast<KdxTextPane *>(obj);
	measure(t);
	const KdxTextPane::State &st = *t->state;
	r->w = 2 * kFrame + 2 * kPadX + kBarWidth + st.columns * st.advance;
	r->h = 2 * kFrame + 2 * kPadY + st.rows * st.lineHeight;
}

static int sizeAllocate(void *obj, const AG_SizeAlloc *a)
{
	KdxTextPane *t = static_cast<KdxTextPane *>(obj);
	KdxTextPane::State &st = *t->state;
	if (a->w <= 2 * kFrame + kBarWidth || a->h <= 2 * kFrame)
		return -1;
	measure(t);
	t->wid.h = a->h;
	t->visibleLines = std::max(1, (a->h - 2 * kFrame - 2 * kPadY) / st.lineHeight);
	st.barVisible = t->visibleLines;
	const int columns = (a->w - 2 * kFrame - 2 * kPadX - kBarWidth) / st.advance;
	if (columns != st.wrapColumns)
		rewrap(t, columns);
	clampOffset(t);

	AG_SizeAlloc bar;
	bar.x = a->w - kFrame - kBarWidth;
	bar.y = kFrame;
	bar.w = kBarWidth;
	bar.h = a->h - 2 * kFrame;
	AG_WidgetSizeAlloc(t->bar, &bar);
	return 0;
}

static void draw(void *obj)
{
	KdxTextPane *t = static_cast<KdxTextPane *>(obj);
	KdxTextPane::State &st = *t->state;
	AG_DrawRect(t, &t->wid.r, &AG_WCOLOR(t, AG_BG_COLOR));

	const AG_Rect inside = {kFrame, kFrame, t->wid.w - 2 * kFrame - kBarWidth,
	                        t->wid.h - 2 * kFrame};
	AG_PushClipRect(t, &inside);
	AG_PushBlendingMode(t, AG_ALPHA_SRC, AG_ALPHA_ONE_MINUS_SRC);
	const int end = std::min(t->lineCount, t->offset + t->visibleLines + 1);
	for (int i = t->offset; i < end; i++) {
		int &s = st.surfaces[i];
		if (s == -1 && !st.lines[i].empty()) {
			AG_TextColor(&AG_WCOLOR(t, AG_TEXT_COLOR));
			if (AG_Surface *rendered = AG_TextRender(st.lines[i].c_str()))
				s = AG_WidgetMapSurface(t, rendered);
		}
		if (s != -1)
			AG_WidgetBlitSurface(t, s, kFrame + kPadX,
			                     kFrame + kPadY + (i - t->offset) * st.lineHeight);
	}
	AG_PopBlendingMode(t);
	AG_PopClipRect(t);

	// Agar draws the right and bottom lines one pixel outside the rectangle.
	const AG_Rect frame = {0, 0, t->wid.w - 1, t->wid.h - 1};
	AG_DrawRectOutline(t, &frame, &AG_WCOLOR(t, AG_LINE_COLOR));
	AG_WidgetDraw(t->bar);
}

static void scrollBy(KdxTextPane *t, int lines)
{
	t->offset += lines;
	clampOffset(t);
	AG_Redraw(t);
}

static void mouseButtonDown(void *obj, AG_MouseButton button, int, int)
{
	KdxTextPane *t = static_cast<KdxTextPane *>(obj);
	if (button == AG_MOUSE_WHEELUP || button == AG_MOUSE_WHEELDOWN)
		scrollBy(t, button == AG_MOUSE_WHEELUP ? -kWheelLines : kWheelLines);
	else if (button == AG_MOUSE_LEFT)
		AG_WidgetFocus(t);
}

static void keyDown(void *obj, AG_KeySym key, AG_KeyMod, AG_Char)
{
	KdxTextPane *t = static_cast<KdxTextPane *>(obj);
	const int page = std::max(1, t->visibleLines - 1);
	switch (key) {
	case AG_KEY_UP:       scrollBy(t, -1); break;
	case AG_KEY_DOWN:     scrollBy(t, 1); break;
	case AG_KEY_PAGEUP:   scrollBy(t, -page); break;
	case AG_KEY_PAGEDOWN: scrollBy(t, page); break;
	case AG_KEY_HOME:     scrollBy(t, -t->lineCount); break;
	case AG_KEY_END:      scrollBy(t, t->lineCount); break;
	default: break;
	}
}

static void init(void *obj)
{
	KdxTextPane *t = static_cast<KdxTextPane *>(obj);
	t->wid.flags |= AG_WIDGET_EXPAND | AG_WIDGET_FOCUSABLE | AG_WIDGET_USE_TEXT;
	t->lineCount = t->visibleLines = t->offset = 0;
	t->state = new KdxTextPane::State;
	t->state->columns = 64;
	t->state->rows = 20;
	t->bar = AG_ScrollbarNew(t, AG_SCROLLBAR_VERT, AG_SCROLLBAR_EXCL);
	t->bar->wid.flags &= ~AG_WIDGET_FOCUSABLE; // see KdxList
	AG_SetInt(t->bar, "min", 0);
	AG_BindInt(t->bar, "max", &t->state->barMax);
	AG_BindInt(t->bar, "visible", &t->state->barVisible);
	AG_BindInt(t->bar, "value", &t->offset);
	AG_SetEvent(t, "font-changed", [](AG_Event *event) {
		KdxTextPane *self = static_cast<KdxTextPane *>(AG_SELF());
		dropSurfaces(self);
		self->state->wrapColumns = 0;
	}, nullptr);
}

static void destroy(void *obj)
{
	delete static_cast<KdxTextPane *>(obj)->state;
}

static AG_WidgetClass *paneClass;

KdxTextPane *KdxTextPaneNew(void *parent, int columns, int rows)
{
	if (paneClass == nullptr) {
		AG_WidgetClass *c = static_cast<AG_WidgetClass *>(AG_CreateClass(
		    "AG_Widget:KdxTextPane", sizeof(KdxTextPane), sizeof(AG_WidgetClass), 1, 0));
		c->_inherit.ver.cid = 0x33000004; // see KdxTitlebarRegister()
		c->_inherit.init = init;
		c->_inherit.destroy = destroy;
		c->draw = draw;
		c->size_request = sizeRequest;
		c->size_allocate = sizeAllocate;
		c->mouse_button_down = mouseButtonDown;
		c->key_down = keyDown;
		paneClass = c;
	}
	KdxTextPane *t =
	    static_cast<KdxTextPane *>(AG_ObjectNew(parent, nullptr, &paneClass->_inherit));
	t->state->columns = columns;
	t->state->rows = rows;
	return t;
}

void KdxTextPaneSetText(KdxTextPane *t, const std::string &text)
{
	KdxTextPane::State &st = *t->state;
	st.paras.clear();
	for (std::size_t start = 0;;) {
		const std::size_t end = text.find('\n', start);
		st.paras.push_back(cleaned(text.substr(start, end - start)));
		if (end == std::string::npos)
			break;
		start = end + 1;
	}
	t->offset = 0;
	if (st.wrapColumns > 0)
		rewrap(t, st.wrapColumns);
	AG_Redraw(t);
}
