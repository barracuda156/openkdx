#pragma once

#include "../agar.hpp"

#include <string>

// Read-only text in a fixed-width font, with a vertical scrollbar. Lines that
// do not fit wrap at the last space of their second half, or else at the edge.
// Each line is rendered once for a width.
struct KdxTextPane {
	struct State;

	AG_Widget wid;
	AG_Scrollbar *bar;
	int lineCount, visibleLines, offset;
	State *state;
};

// It asks for room for columns and rows of text.
KdxTextPane *KdxTextPaneNew(void *parent, int columns, int rows);
void KdxTextPaneSetText(KdxTextPane *pane, const std::string &text);
