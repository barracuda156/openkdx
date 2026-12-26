#pragma once

#include "../agar.hpp"

#include <string>

// A text surface of a widget, rendered again only when the text or its colour
// changes. Use inside draw(), where the widget's font is current.
struct KdxCachedText {
	std::string text;
	AG_Color color{};
	int surface = -1;
};

// The surface for text, or -1 for an empty text.
int KdxCachedTextGet(void *widget, KdxCachedText &cache, const std::string &text,
                     const AG_Color &color);
void KdxCachedTextDrop(void *widget, KdxCachedText &cache);

// The first line of text, shortened with "..." to width in the current font.
std::string KdxFitText(const std::string &text, int width);
