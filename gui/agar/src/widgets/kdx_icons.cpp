#include "kdx_icons.hpp"

static AG_Color rgb(Uint8 r, Uint8 g, Uint8 b)
{
	AG_Color c;
	AG_ColorRGB_8(&c, r, g, b);
	return c;
}

static void fill(void *widget, int x, int y, int w, int h, const AG_Color &c)
{
	const AG_Rect r = {x, y, w, h};
	AG_DrawRect(widget, &r, &c);
}

// Rows of the arrow pointing down, without the outline: first column and width.
static const struct {
	int x, w;
} arrowRows[] = {{2, 3}, {2, 3}, {2, 3}, {2, 3}, {2, 3}, {2, 3}, {0, 7}, {1, 5}, {2, 3}, {3, 1}};
constexpr int kArrowRows = sizeof(arrowRows) / sizeof(arrowRows[0]);

static void arrowShape(void *widget, int x, int y, bool up, const AG_Color &c)
{
	for (int i = 0; i < kArrowRows; i++) {
		const int row = up ? kArrowRows - 1 - i : i;
		fill(widget, x + arrowRows[i].x, y + row, arrowRows[i].w, 1, c);
	}
}

void KdxDrawArrow(void *widget, int x, int y, bool up)
{
	const AG_Color outline = rgb(0x11, 0x11, 0x11);
	for (int dy = 0; dy <= 2; dy++)
		for (int dx = 0; dx <= 2; dx++)
			arrowShape(widget, x + dx, y + dy, up, outline);
	arrowShape(widget, x + 1, y + 1, up, up ? rgb(0xf0, 0xa0, 0x50) : rgb(0x5b, 0xa8, 0xf5));
}

void KdxDrawServerIcon(void *widget, int x, int y, bool lit)
{
	const AG_Color outline = rgb(0x11, 0x11, 0x11), face = rgb(0x9a, 0x9a, 0x9a);
	const AG_Color slot = rgb(0x55, 0x55, 0x55);
	const AG_Color light = lit ? rgb(0x4f, 0xdc, 0x4f) : slot;
	for (int unit = 0; unit < 2; unit++) {
		const int top = y + unit * 6;
		fill(widget, x, top, kKdxServerIconWidth, 5, outline);
		fill(widget, x + 1, top + 1, kKdxServerIconWidth - 2, 3, face);
		fill(widget, x + 2, top + 2, 4, 1, slot);
		fill(widget, x + 8, top + 2, 2, 1, light);
	}
}

void KdxDrawTransferIcon(void *widget, int x, int y)
{
	KdxDrawArrow(widget, x, y, false);
	KdxDrawArrow(widget, x + kKdxTransferIconWidth - kKdxArrowWidth, y, true);
}
