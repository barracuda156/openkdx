#pragma once

#include "agar.hpp"

#include <cstdint>
#include <string>

template <class T> T classOf(void (T::*)());

// Agar event handler that calls a member function of the object passed as "%p".
template <auto Method> void call(AG_Event *event)
{
	using T = decltype(classOf(Method));
	(static_cast<T *>(AG_PTR(1))->*Method)();
}

// Call once, after AG_InitGraphics().
void registerWidgets();

struct WindowParts {
	AG_Window *window;
	AG_Box *body;
};

WindowParts makeWindow(const char *caption, Uint flags = 0);
// Leaves room for the menu bar where windows are placed on the real screen. The
// contents need to be complete: they set the smallest size.
void placeWindow(AG_Window *window, int x, int y, int w, int h);
void showAndFocus(AG_Window *window);

AG_Box *makeButtonRow(AG_Box *parent);
AG_Button *makeButton(AG_Box *row, const char *label, AG_EventFn fn = nullptr,
                      void *arg = nullptr);

// Also redoes the layout: a label does not claim room for its new text.
void setLabel(AG_Label *label, const std::string &text);

// Agar's built-in textbox buffer is fixed at a few dozen bytes.
AG_Textbox *makeTextbox(void *parent, Uint flags);

// Framed, read-only and word-wrapped. Takes the free space.
AG_Textbox *makeTextView(AG_Box *parent);
void setTextView(AG_Textbox *view, const std::string &text);

std::string formatSize(std::uint64_t bytes);

// Text from a peer, without the control characters Agar would interpret.
std::string printable(std::string text);
