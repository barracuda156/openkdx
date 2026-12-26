#pragma once

#include "../agar.hpp"

#include <string>

// A button that shows a choice, its text at the left and an arrow at the
// right; it opens a menu. Posts "popup-pressed" when the left button goes
// down on it. The text is shortened to the width.
struct KdxPopupButton {
	struct State;

	AG_Widget wid;
	State *state;
};

KdxPopupButton *KdxPopupButtonNew(void *parent);
void KdxPopupButtonSetText(KdxPopupButton *button, const std::string &text);
