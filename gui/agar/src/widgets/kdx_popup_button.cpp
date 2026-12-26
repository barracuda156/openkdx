#include "kdx_popup_button.hpp"

#include "kdx_text.hpp"

constexpr int kArrowWidth = 9;
constexpr int kLeastTextWidth = 60;

struct KdxPopupButton::State {
	std::string text;
	int surface = -1;
	int fittedTo = -1; // the width the surface was made for
};

static int arrowBox(const KdxPopupButton *b)
{
	return kArrowWidth + b->wid.paddingRight + b->wid.paddingLeft;
}

static void dropText(KdxPopupButton *b)
{
	if (b->state->surface != -1)
		AG_WidgetUnmapSurface(b, b->state->surface);
	b->state->surface = -1;
}

static void draw(void *obj)
{
	KdxPopupButton *b = static_cast<KdxPopupButton *>(obj);
	KdxPopupButton::State &st = *b->state;
	const int w = b->wid.w, h = b->wid.h;
	AG_DrawBoxRaised(b, &b->wid.r, &AG_WCOLOR(b, AG_FG_COLOR));

	const int divider = w - arrowBox(b);
	AG_DrawLineV(b, divider, 2, h - 3, &AG_WCOLOR(b, AG_LOW_COLOR));
	AG_DrawLineV(b, divider + 1, 2, h - 3, &AG_WCOLOR(b, AG_HIGH_COLOR));
	const int left = divider + 1 + (w - divider - 1 - kArrowWidth) / 2;
	const int top = (h - (kArrowWidth + 1) / 2) / 2;
	for (int i = 0; 2 * i < kArrowWidth; i++)
		AG_DrawLineH(b, left + i, left + kArrowWidth - 1 - i, top + i,
		             &AG_WCOLOR(b, AG_TEXT_COLOR));

	const int width = divider - b->wid.paddingLeft - b->wid.paddingRight;
	if (st.surface != -1 && st.fittedTo != width)
		dropText(b);
	if (st.surface == -1 && !st.text.empty() && width > 0) {
		AG_TextColor(&AG_WCOLOR(b, AG_TEXT_COLOR));
		if (AG_Surface *s = AG_TextRender(KdxFitText(st.text, width).c_str()))
			st.surface = AG_WidgetMapSurface(b, s);
		st.fittedTo = width;
	}
	if (st.surface != -1) {
		AG_PushBlendingMode(b, AG_ALPHA_SRC, AG_ALPHA_ONE_MINUS_SRC);
		AG_WidgetBlitSurface(b, st.surface, b->wid.paddingLeft, b->wid.paddingTop);
		AG_PopBlendingMode(b);
	}
}

static void sizeRequest(void *obj, AG_SizeReq *r)
{
	const KdxPopupButton *b = static_cast<const KdxPopupButton *>(obj);
	int w, h;
	AG_TextSize("Ag", &w, &h);
	r->w = b->wid.paddingLeft + kLeastTextWidth + b->wid.paddingRight + arrowBox(b);
	r->h = b->wid.paddingTop + h + b->wid.paddingBottom;
}

static int sizeAllocate(void *obj, const AG_SizeAlloc *a)
{
	return a->w < arrowBox(static_cast<KdxPopupButton *>(obj)) || a->h < 4 ? -1 : 0;
}

static void mouseButtonDown(void *obj, AG_MouseButton button, int, int)
{
	if (button == AG_MOUSE_LEFT)
		AG_PostEvent(obj, "popup-pressed", nullptr);
}

static void init(void *obj)
{
	KdxPopupButton *b = static_cast<KdxPopupButton *>(obj);
	b->wid.flags |= AG_WIDGET_HFILL | AG_WIDGET_USE_TEXT;
	b->state = new KdxPopupButton::State;
	AG_SetEvent(b, "font-changed", [](AG_Event *event) {
		dropText(static_cast<KdxPopupButton *>(AG_SELF()));
	}, nullptr);
}

static void destroy(void *obj)
{
	delete static_cast<KdxPopupButton *>(obj)->state;
}

// Made on first use, so that ui.cpp need not know the class.
static AG_WidgetClass *popupClass()
{
	static AG_WidgetClass *c = nullptr;
	if (c != nullptr)
		return c;
	c = static_cast<AG_WidgetClass *>(AG_CreateClass(
	    "AG_Widget:KdxPopupButton", sizeof(KdxPopupButton), sizeof(AG_WidgetClass), 1, 0));
	c->_inherit.ver.cid = 0x32000002; // see KdxTitlebarRegister()
	c->_inherit.init = init;
	c->_inherit.destroy = destroy;
	c->draw = draw;
	c->size_request = sizeRequest;
	c->size_allocate = sizeAllocate;
	c->mouse_button_down = mouseButtonDown;
	return c;
}

KdxPopupButton *KdxPopupButtonNew(void *parent)
{
	return static_cast<KdxPopupButton *>(AG_ObjectNew(parent, nullptr, &popupClass()->_inherit));
}

void KdxPopupButtonSetText(KdxPopupButton *b, const std::string &text)
{
	if (b->state->text == text)
		return;
	b->state->text = text;
	dropText(b);
	AG_Redraw(b);
}
