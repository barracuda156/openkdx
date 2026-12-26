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

// Calls Method of object when the key goes down while the window has the
// focus, whichever of its widgets has it. body is the window's body.
template <auto Method> void onKey(AG_Window *window, AG_Box *body, AG_KeySym key, void *object)
{
	AGWIDGET(body)->flags |= AG_WIDGET_UNFOCUSED_KEYDOWN;
	AG_AddEvent(body, "key-down", [](AG_Event *event) {
		if (AG_INT(3) == AG_INT(4) && AG_WindowIsFocused(static_cast<AG_Window *>(AG_PTR(2))))
			call<Method>(event);
	}, "%p,%p,%i", object, window, static_cast<int>(key));
}

// Calls Method of object when Return is pressed in the textbox. Agar reports
// Return when the key comes up, so a Return pressed in another window that
// closed on it would count as well; it is left out.
template <auto Method> void onReturn(AG_Textbox *textbox, void *object)
{
	AG_SetEvent(textbox, "textbox-return", [](AG_Event *event) {
		if (AGTEXTBOX(AG_SELF())->ed->flags & AG_EDITABLE_RETURN_HELD)
			call<Method>(event);
	}, "%p", object);
}

// Call once, after AG_InitGraphics().
void registerWidgets();

struct WindowParts {
	AG_Window *window;
	AG_Box *body;
};

WindowParts makeWindow(const char *caption, Uint flags = 0);
// Leaves room for the menu bar where windows are placed on the real screen. The
// contents need to be complete: they set the smallest size, and a width or
// height of -1 takes what they ask for.
void placeWindow(AG_Window *window, int x, int y, int w, int h);
void showAndFocus(AG_Window *window);
// The title bar shows the new caption at the next draw.
void setCaption(AG_Window *window, const std::string &text);

AG_Box *makeButtonRow(AG_Box *parent);
AG_Button *makeButton(AG_Box *row, const char *label, AG_EventFn fn = nullptr,
                      void *arg = nullptr);

// Dialogs: white captions, and buttons of the original's width in a row at the
// bottom right. The default button, the one Return presses, has a red frame.
AG_Label *makeFormLabel(void *parent, const char *text);
AG_Box *makeDialogButtonRow(AG_Box *body);
AG_Button *makeDialogButton(AG_Box *row, const char *label, AG_EventFn fn, void *arg,
                            bool isDefault = false);

// Also redoes the layout: a label does not claim room for its new text.
void setLabel(AG_Label *label, const std::string &text);
// Lines no wider than width in the font. A word is broken only when it is too
// wide alone, as a file name or an address can be.
std::string wrapText(const std::string &text, int width, AG_Font *font);

// Agar's built-in textbox buffer is fixed at a few dozen bytes.
AG_Textbox *makeTextbox(void *parent, Uint flags);
std::string textOf(AG_Textbox *textbox);
void setText(AG_Textbox *textbox, const std::string &text);

// Framed, read-only and word-wrapped. Takes the free space.
AG_Textbox *makeTextView(AG_Box *parent);
void setTextView(AG_Textbox *view, const std::string &text);

std::string formatSize(std::uint64_t bytes);

// Text from a peer, without the control characters Agar would interpret.
std::string printable(std::string text);
