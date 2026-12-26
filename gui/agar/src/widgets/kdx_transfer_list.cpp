#include "kdx_transfer_list.hpp"

#include "kdx_icons.hpp"
#include "kdx_text.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

constexpr int kFrame = 1;
constexpr int kBarWidth = 14;
constexpr int kInset = 6;
constexpr int kTextX = kInset + kKdxArrowWidth + 5;
constexpr int kPad = 3;
constexpr int kGap = 2;
constexpr int kProgressHeight = 7;
constexpr int kPreferredBlocks = 3;

struct KdxTransferList::State {
	// A line of text: shortened to the width, then rendered.
	struct Line {
		std::string source, fitted;
		int width = -1;
		KdxCachedText shown;
	};
	struct Block {
		KdxTransferItem item;
		Line title, status;
	};

	std::vector<Block> blocks;
	std::uint32_t selectedId = 0;
	bool hasSelection = false;
	int blockHeight = 1;
	int lineHeight = 1;
};

static int blockHeight(int lineHeight)
{
	return 2 * kPad + 2 * lineHeight + 2 * kGap + kProgressHeight + 1; // and the separator
}

AG_Rect KdxTransferListBlockRect(const KdxTransferList *l, int index)
{
	AG_Rect r;
	r.x = kFrame;
	r.y = kFrame + index * l->state->blockHeight - l->offset;
	r.w = l->wid.w - 2 * kFrame - kBarWidth;
	r.h = l->state->blockHeight;
	return r;
}

static int troughWidth(const KdxTransferList *l)
{
	return std::max(0, l->wid.w - 2 * kFrame - kBarWidth - kTextX - kInset);
}

static int filledPixels(const KdxTransferItem &item, int trough)
{
	const double f = std::max(0.0, std::min(1.0, item.fraction));
	return static_cast<int>(std::lround(f * std::max(0, trough - 2)));
}

static void dropLine(KdxTransferList *l, KdxTransferList::State::Line &line)
{
	KdxCachedTextDrop(l, line.shown);
	line.width = -1;
}

static void dropBlock(KdxTransferList *l, KdxTransferList::State::Block &b)
{
	dropLine(l, b.title);
	dropLine(l, b.status);
}

static void drawLine(KdxTransferList *l, KdxTransferList::State::Line &line,
                     const std::string &text, int x, int y, int width, const AG_Color &color)
{
	if (line.width != width || line.source != text) {
		line.source = text;
		line.width = width;
		line.fitted = KdxFitText(text, width);
	}
	const int s = KdxCachedTextGet(l, line.shown, line.fitted, color);
	if (s != -1)
		AG_WidgetBlitSurface(l, s, x, y);
}

static AG_Color rgb(Uint8 r, Uint8 g, Uint8 b)
{
	AG_Color c;
	AG_ColorRGB_8(&c, r, g, b);
	return c;
}

static void drawBlock(KdxTransferList *l, int index)
{
	KdxTransferList::State &st = *l->state;
	KdxTransferList::State::Block &b = st.blocks[index];
	const AG_Rect r = KdxTransferListBlockRect(l, index);
	const bool selected = st.hasSelection && st.selectedId == b.item.id;
	if (selected) {
		const AG_Rect face = {r.x, r.y, r.w, r.h - 1};
		AG_DrawRect(l, &face, &AG_WCOLOR(l, AG_SELECTION_COLOR));
	}
	const AG_Color text = AG_WCOLOR(l, selected ? AG_LOW_COLOR : AG_TEXT_COLOR);
	const AG_Color failed = selected ? text : rgb(0xff, 0x80, 0x70);
	const int width = r.w - kTextX - kInset;

	int y = r.y + kPad;
	KdxDrawArrow(l, r.x + kInset - 1, y + (st.lineHeight - kKdxArrowHeight) / 2, b.item.upload);
	drawLine(l, b.title, b.item.title, r.x + kTextX, y, width, text);

	y += st.lineHeight + kGap;
	const AG_Rect trough = {r.x + kTextX, y, troughWidth(l), kProgressHeight};
	AG_DrawRect(l, &trough, &AG_WCOLOR(l, AG_FG_COLOR));
	const int filled = filledPixels(b.item, trough.w);
	if (filled > 0) {
		const AG_Rect fill = {trough.x + 1, trough.y + 1, filled, trough.h - 2};
		const AG_Color stopped = rgb(0x6a, 0x6a, 0x6a);
		AG_DrawRect(l, &fill,
		            b.item.bar == KdxTransferItem::Bar::Stopped ? &stopped
		                                                        : &AG_WCOLOR(l, AG_HIGH_COLOR));
	}

	y += kProgressHeight + kGap;
	drawLine(l, b.status, b.item.status, r.x + kTextX, y, width, b.item.failed ? failed : text);
	AG_DrawLineH(l, r.x, r.x + r.w - 1, r.y + r.h - 1, &AG_WCOLOR(l, AG_LINE_COLOR));
}

static void draw(void *obj)
{
	KdxTransferList *l = static_cast<KdxTransferList *>(obj);
	AG_DrawRect(l, &l->wid.r, &AG_WCOLOR(l, AG_BG_COLOR));

	const AG_Rect inside = {kFrame, kFrame, l->wid.w - 2 * kFrame - kBarWidth,
	                        l->wid.h - 2 * kFrame};
	AG_PushClipRect(l, &inside);
	AG_PushBlendingMode(l, AG_ALPHA_SRC, AG_ALPHA_ONE_MINUS_SRC);
	for (int i = l->offset / l->state->blockHeight; i < l->count; i++) {
		if (KdxTransferListBlockRect(l, i).y >= l->wid.h)
			break;
		drawBlock(l, i);
	}
	AG_PopBlendingMode(l);
	AG_PopClipRect(l);

	// Agar draws the right and bottom lines one pixel outside the rectangle.
	const AG_Rect frame = {0, 0, l->wid.w - 1, l->wid.h - 1};
	AG_DrawRectOutline(l, &frame, &AG_WCOLOR(l, AG_LINE_COLOR));
	AG_WidgetDraw(l->bar);
}

static void updateRange(KdxTransferList *l)
{
	l->total = l->count * l->state->blockHeight;
	l->offset = std::max(0, std::min(l->offset, l->total - l->view));
}

static void sizeRequest(void *obj, AG_SizeReq *r)
{
	const KdxTransferList *l = static_cast<const KdxTransferList *>(obj);
	r->w = 2 * kFrame + kBarWidth + kTextX + kInset + 200;
	r->h = 2 * kFrame + kPreferredBlocks * blockHeight(AGWIDGET_FONT(l)->lineskip);
}

static int sizeAllocate(void *obj, const AG_SizeAlloc *a)
{
	KdxTransferList *l = static_cast<KdxTransferList *>(obj);
	KdxTransferList::State &st = *l->state;
	if (a->w <= 2 * kFrame + kBarWidth || a->h <= 2 * kFrame)
		return -1;
	st.lineHeight = AGWIDGET_FONT(l)->lineskip;
	st.blockHeight = blockHeight(st.lineHeight);
	l->view = a->h - 2 * kFrame;
	l->wid.h = a->h;
	updateRange(l);
	AG_SetInt(l->bar, "inc", st.blockHeight);

	AG_SizeAlloc bar;
	bar.x = a->w - kFrame - kBarWidth;
	bar.y = kFrame;
	bar.w = kBarWidth;
	bar.h = a->h - 2 * kFrame;
	AG_WidgetSizeAlloc(l->bar, &bar);
	return 0;
}

static int indexOf(const KdxTransferList *l, std::uint32_t id)
{
	const auto &blocks = l->state->blocks;
	for (std::size_t i = 0; i < blocks.size(); i++)
		if (blocks[i].item.id == id)
			return static_cast<int>(i);
	return -1;
}

int KdxTransferListSelected(const KdxTransferList *l)
{
	return l->state->hasSelection ? indexOf(l, l->state->selectedId) : -1;
}

void KdxTransferListScrollTo(KdxTransferList *l, int index)
{
	if (index < 0 || index >= l->count)
		return;
	const int top = index * l->state->blockHeight, bottom = top + l->state->blockHeight;
	if (top < l->offset)
		l->offset = top;
	else if (bottom > l->offset + l->view)
		l->offset = bottom - l->view;
	updateRange(l);
	AG_Redraw(l);
}

void KdxTransferListSelect(KdxTransferList *l, int index)
{
	KdxTransferList::State &st = *l->state;
	st.hasSelection = index >= 0 && index < l->count;
	st.selectedId = st.hasSelection ? st.blocks[index].item.id : 0;
	KdxTransferListScrollTo(l, index);
	AG_Redraw(l);
}

static void mouseButtonDown(void *obj, AG_MouseButton button, int x, int y)
{
	KdxTransferList *l = static_cast<KdxTransferList *>(obj);
	if (button == AG_MOUSE_WHEELUP || button == AG_MOUSE_WHEELDOWN) {
		l->offset += (button == AG_MOUSE_WHEELUP ? -1 : 1) * l->state->blockHeight;
		updateRange(l);
		AG_Redraw(l);
		return;
	}
	// Control with the button is the right button of a mouse that has one.
	const bool context = button == AG_MOUSE_RIGHT ||
	                     (button == AG_MOUSE_LEFT && (AG_GetModState(l) & AG_KEYMOD_CTRL));
	if ((button != AG_MOUSE_LEFT && !context) || x >= l->wid.w - kFrame - kBarWidth)
		return;
	AG_WidgetFocus(l);
	int index = y < kFrame ? -1 : (y - kFrame + l->offset) / l->state->blockHeight;
	if (index >= l->count)
		index = -1;
	KdxTransferListSelect(l, index);
	if (context)
		AG_PostEvent(l, "transfer-context", "%i,%i,%i", index, x, y);
}

static void keyDown(void *obj, AG_KeySym key, AG_KeyMod, AG_Char)
{
	KdxTransferList *l = static_cast<KdxTransferList *>(obj);
	const int selected = KdxTransferListSelected(l);
	int index = selected;
	switch (key) {
	case AG_KEY_UP:   index = selected - 1; break;
	case AG_KEY_DOWN: index = selected + 1; break;
	case AG_KEY_HOME: index = 0; break;
	case AG_KEY_END:  index = l->count - 1; break;
	case AG_KEY_DELETE:
	case AG_KEY_BACKSPACE:
		if (selected != -1)
			AG_PostEvent(l, "transfer-delete", "%i", selected);
		return;
	default:
		return;
	}
	if (l->count > 0)
		KdxTransferListSelect(l, std::max(0, std::min(index, l->count - 1)));
}

static void init(void *obj)
{
	KdxTransferList *l = static_cast<KdxTransferList *>(obj);
	l->wid.flags |= AG_WIDGET_EXPAND | AG_WIDGET_FOCUSABLE | AG_WIDGET_USE_TEXT;
	l->count = l->offset = l->total = l->view = 0;
	l->state = new KdxTransferList::State;
	l->bar = AG_ScrollbarNew(l, AG_SCROLLBAR_VERT, AG_SCROLLBAR_EXCL);
	l->bar->wid.flags &= ~AG_WIDGET_FOCUSABLE; // see KdxList
	AG_SetInt(l->bar, "min", 0);
	AG_BindInt(l->bar, "max", &l->total);
	AG_BindInt(l->bar, "visible", &l->view);
	AG_BindInt(l->bar, "value", &l->offset);
	AG_SetEvent(l, "font-changed", [](AG_Event *event) {
		KdxTransferList *self = static_cast<KdxTransferList *>(AG_SELF());
		for (auto &b : self->state->blocks)
			dropBlock(self, b);
	}, nullptr);
}

static void destroy(void *obj)
{
	delete static_cast<KdxTransferList *>(obj)->state;
}

static AG_WidgetClass *listClass;

KdxTransferList *KdxTransferListNew(void *parent)
{
	if (listClass == nullptr) {
		AG_WidgetClass *c = static_cast<AG_WidgetClass *>(AG_CreateClass(
		    "AG_Widget:KdxTransferList", sizeof(KdxTransferList), sizeof(AG_WidgetClass), 1, 0));
		c->_inherit.ver.cid = 0x33000003; // see KdxTitlebarRegister()
		c->_inherit.init = init;
		c->_inherit.destroy = destroy;
		c->draw = draw;
		c->size_request = sizeRequest;
		c->size_allocate = sizeAllocate;
		c->mouse_button_down = mouseButtonDown;
		c->key_down = keyDown;
		listClass = c;
	}
	return static_cast<KdxTransferList *>(
	    AG_ObjectNew(parent, nullptr, &listClass->_inherit));
}

static bool looksTheSame(const KdxTransferItem &a, const KdxTransferItem &b, int trough)
{
	return a.upload == b.upload && a.title == b.title && a.status == b.status &&
	       a.bar == b.bar && a.failed == b.failed &&
	       filledPixels(a, trough) == filledPixels(b, trough);
}

void KdxTransferListSet(KdxTransferList *l, std::vector<KdxTransferItem> items)
{
	KdxTransferList::State &st = *l->state;
	const int trough = troughWidth(l);
	bool changed = items.size() != st.blocks.size();
	std::vector<KdxTransferList::State::Block> blocks(items.size());
	for (std::size_t i = 0; i < items.size(); i++) {
		const int old = indexOf(l, items[i].id);
		if (old != -1) {
			KdxTransferList::State::Block &b = st.blocks[old];
			const int top = static_cast<int>(i) * st.blockHeight;
			const bool shown = top < l->offset + l->view && top + st.blockHeight > l->offset;
			if (old != static_cast<int>(i) || (shown && !looksTheSame(b.item, items[i], trough)))
				changed = true;
			blocks[i].title = std::move(b.title);
			blocks[i].status = std::move(b.status);
			b.title = {};
			b.status = {};
		}
		blocks[i].item = std::move(items[i]);
	}
	for (auto &b : st.blocks)
		dropBlock(l, b);
	st.blocks = std::move(blocks);
	l->count = static_cast<int>(st.blocks.size());
	if (st.hasSelection && indexOf(l, st.selectedId) == -1) {
		st.hasSelection = false;
		changed = true;
	}
	updateRange(l);
	if (changed)
		AG_Redraw(l);
}
