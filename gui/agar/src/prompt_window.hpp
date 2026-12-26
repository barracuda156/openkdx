#pragma once

#include "ui.hpp"

#include <functional>
#include <string>

// A small window that asks for one line of text, over Cancel and a default
// button. Return in the field presses the default button, Escape Cancel.
struct PromptWindow {
	// Gets the text; false keeps the window open.
	using Submit = std::function<bool(const std::string &)>;

	PromptWindow();

	void ask(const std::string &title, const std::string &caption, const std::string &text,
	         const std::string &action, Submit submit);
	void submit();
	void cancel();

	AG_Window *window;
	AG_Label *caption;
	AG_Textbox *field;
	AG_Button *okButton;

private:
	Submit submit_;
};
