#include "kdx_status_line.hpp"

#include "kdx_draw.hpp"
#include "kdx_icons.hpp"
#include "kdx_text.hpp"

#include <algorithm>
#include <initializer_list>

constexpr int kLeft = 14;
constexpr int kIconGap = 5;

struct KdxStatusLine::State {
	std::string text;
	int connections = 0, transfers = 0;
	KdxCachedText shownText, shownConnections, shownTransfers;
};

static void dropSurfaces(KdxStatusLine *l)
{
	for (KdxCachedText *c : {&l->state->shownText, &l->state->shownConnections,
	                         &l->state->shownTransfers})
		KdxCachedTextDrop(l, *c);
}

static void sizeRequest(void *obj, AG_SizeReq *r)
{
	r->w = 2 * kLeft + 2 * kKdxTransferIconWidth + 40;
	r->h = std::max(AGWIDGET_FONT(obj)->lineskip, kKdxTransferIconHeight) + 4;
}

// Centred on the line.
static void blitText(KdxStatusLine *l, KdxCachedText &cache, const std::string &text, int x)
{
	const int s = KdxCachedTextGet(l, cache, text, AG_WCOLOR(l, AG_TEXT_COLOR));
	if (s != -1)
		AG_WidgetBlitSurface(l, s, x, (l->wid.h - AGWIDGET_SURFACE(l, s)->h) / 2);
}

static void draw(void *obj)
{
	KdxStatusLine *l = static_cast<KdxStatusLine *>(obj);
	const KdxStatusLine::State &st = *l->state;
	KdxFill(l, l->wid.r, &AG_WCOLOR(l, AG_BG_COLOR));
	AG_PushBlendingMode(l, AG_ALPHA_SRC, AG_ALPHA_ONE_MINUS_SRC);
	if (!st.text.empty()) {
		blitText(l, l->state->shownText, st.text, kLeft);
	} else {
		const int second = l->wid.w / 2 + kIconGap;
		KdxDrawServerIcon(l, kLeft, (l->wid.h - kKdxServerIconHeight) / 2, st.connections > 0);
		blitText(l, l->state->shownConnections, std::to_string(st.connections),
		         kLeft + kKdxServerIconWidth + kIconGap);
		KdxDrawTransferIcon(l, second, (l->wid.h - kKdxTransferIconHeight) / 2);
		blitText(l, l->state->shownTransfers, std::to_string(st.transfers),
		         second + kKdxTransferIconWidth + kIconGap);
	}
	AG_PopBlendingMode(l);
}

static void init(void *obj)
{
	KdxStatusLine *l = static_cast<KdxStatusLine *>(obj);
	l->wid.flags |= AG_WIDGET_HFILL | AG_WIDGET_USE_TEXT;
	l->state = new KdxStatusLine::State;
	AG_SetEvent(l, "font-changed", [](AG_Event *event) {
		dropSurfaces(static_cast<KdxStatusLine *>(AG_SELF()));
	}, nullptr);
}

static void destroy(void *obj)
{
	delete static_cast<KdxStatusLine *>(obj)->state;
}

static AG_WidgetClass *lineClass;

KdxStatusLine *KdxStatusLineNew(void *parent)
{
	if (lineClass == nullptr) {
		AG_WidgetClass *c = static_cast<AG_WidgetClass *>(AG_CreateClass(
		    "AG_Widget:KdxStatusLine", sizeof(KdxStatusLine), sizeof(AG_WidgetClass), 1, 0));
		c->_inherit.ver.cid = 0x33000002; // see KdxTitlebarRegister()
		c->_inherit.init = init;
		c->_inherit.destroy = destroy;
		c->draw = draw;
		c->size_request = sizeRequest;
		lineClass = c;
	}
	return static_cast<KdxStatusLine *>(AG_ObjectNew(parent, nullptr, &lineClass->_inherit));
}

void KdxStatusLineSet(KdxStatusLine *l, const std::string &text, int connections, int transfers)
{
	KdxStatusLine::State &st = *l->state;
	if (st.text == text && st.connections == connections && st.transfers == transfers)
		return;
	st.text = text;
	st.connections = connections;
	st.transfers = transfers;
	AG_Redraw(l);
}
