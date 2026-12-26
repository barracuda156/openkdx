#pragma once

#include "ui.hpp"

#include <kdx/events.hpp>

#include <functional>
#include <string>

// The window titled "KDX" that tells the user something, with an OK button.
// Return and Escape close it. A message that comes while it is open is added
// below the one shown.
struct MessageWindow {
	MessageWindow();

	void show(const std::string &message);
	void close();

	AG_Window *window;
	AG_Label *text;

private:
	std::string shown_;
	bool opened_ = false;
};

// The window titled "KDX" that asks before something is done, with Cancel and
// a default button named for the action. Return presses the default button,
// Escape Cancel. A new question replaces one that is open.
struct ConfirmWindow {
	ConfirmWindow();

	void ask(const std::string &question, const std::string &action, std::function<void()> yes);
	void accept();
	void cancel();

	AG_Window *window;
	AG_Label *text;
	AG_Button *yesButton;

private:
	std::function<void()> yes_;
	bool opened_ = false;
};

// Shows the window as tall as its contents ask, at x, y the first time.
// opened is for the caller to keep, false at first.
void showFitted(AG_Window *window, bool &opened, int x, int y, int width);

// What the user reads when the server refuses a command.
std::string failureMessage(const kdx::Failure &failure);
// A reason from the core, which is lower case without a full stop, as a sentence.
std::string asSentence(std::string reason);
