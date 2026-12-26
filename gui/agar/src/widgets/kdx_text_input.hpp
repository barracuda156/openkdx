#pragma once

#include "../agar.hpp"

#include <string>

// A text field of several lines for chat and private messages. The text is
// one paragraph: it wraps at the field's width and has no line breaks.
// Return posts "input-return" to the widget and changes nothing.
struct KdxTextInput {
	struct State;

	AG_Widget wid;
	AG_Scrollbar *bar;
	int lineCount, visibleLines, offset; // offset is the first line shown
	bool barShown;
	State *state;
};

KdxTextInput *KdxTextInputNew(void *parent, int rows);
std::string KdxTextInputText(const KdxTextInput *input);   // UTF-8
void KdxTextInputSetText(KdxTextInput *input, const std::string &utf8); // caret to the end
void KdxTextInputRegister();

// For checks. Positions count characters; start == end is no selection.
// Rectangles are in widget coordinates and one line high: the caret as it is
// drawn, and a character with its advance.
int KdxTextInputCaret(const KdxTextInput *input);
void KdxTextInputSelection(const KdxTextInput *input, int *start, int *end);
int KdxTextInputLineStart(const KdxTextInput *input, int line);
AG_Rect KdxTextInputCaretRect(const KdxTextInput *input);
AG_Rect KdxTextInputCharRect(const KdxTextInput *input, int index);
// Layouts and rendered lines since the widget was made.
void KdxTextInputCounts(const KdxTextInput *input, int *layouts, int *renders);
