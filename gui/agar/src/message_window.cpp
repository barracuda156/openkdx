#include "message_window.hpp"

#include "window_geometry.hpp"

#include <cctype>
#include <utility>

constexpr int kWidth = 360;
constexpr int kTextWidth = kWidth - 2 - 2 * 12 - 4; // outline, body and label padding

static AG_Box *makeBody(AG_Window **window)
{
	auto [win, body] = makeWindow("KDX", AG_WINDOW_NORESIZE);
	*window = win;
	AG_SetPadding(body, "10 12 6 12");
	AG_BoxSetSpacing(body, 12);
	return body;
}

static void setMessage(AG_Label *label, const std::string &text)
{
	setLabel(label, wrapText(printable(text), kTextWidth, AGWIDGET_FONT(label)));
}

void showFitted(AG_Window *window, bool &opened, int x, int y, int width)
{
	if (opened) {
		// The way a window that has been on screen is resized under cocoa.
		const AG_Widget *w = AGWIDGET(window);
		AG_SizeReq size;
		AG_WidgetSizeReq(window, &size);
		setWindowGeometry(window, {w->x, w->y, w->w, size.h});
	} else {
		placeWindow(window, x, y, width, -1);
	}
	opened = true;
	showAndFocus(window);
}

MessageWindow::MessageWindow()
{
	AG_Box *body = makeBody(&window);
	text = makeFormLabel(body, "");
	makeDialogButton(makeDialogButtonRow(body), "OK", call<&MessageWindow::close>, this, true);
	onKey<&MessageWindow::close>(window, body, AG_KEY_RETURN, this);
	onKey<&MessageWindow::close>(window, body, AG_KEY_ESCAPE, this);
	placeWindow(window, 470, 300, kWidth, -1);
}

void MessageWindow::show(const std::string &message)
{
	shown_ = window->visible ? shown_ + "\n\n" + message : message;
	setMessage(text, shown_);
	showFitted(window, opened_, 470, 300, kWidth);
}

void MessageWindow::close()
{
	AG_WindowHide(window);
}

ConfirmWindow::ConfirmWindow()
{
	AG_Box *body = makeBody(&window);
	text = makeFormLabel(body, "");
	AG_Box *row = makeDialogButtonRow(body);
	makeDialogButton(row, "Cancel", call<&ConfirmWindow::cancel>, this);
	yesButton = makeDialogButton(row, "OK", call<&ConfirmWindow::accept>, this, true);
	onKey<&ConfirmWindow::accept>(window, body, AG_KEY_RETURN, this);
	onKey<&ConfirmWindow::cancel>(window, body, AG_KEY_ESCAPE, this);
	placeWindow(window, 470, 300, kWidth, -1);
}

void ConfirmWindow::ask(const std::string &question, const std::string &action,
                        std::function<void()> yes)
{
	yes_ = std::move(yes);
	setMessage(text, question);
	AG_ButtonTextS(yesButton, action.c_str());
	showFitted(window, opened_, 470, 300, kWidth);
}

void ConfirmWindow::accept()
{
	AG_WindowHide(window);
	const std::function<void()> yes = std::move(yes_);
	yes_ = nullptr;
	if (yes)
		yes();
}

void ConfirmWindow::cancel()
{
	AG_WindowHide(window);
	yes_ = nullptr;
}

std::string failureMessage(const kdx::Failure &failure)
{
	static const struct {
		const char *action;
		const char *what;
	} kWhat[] = {
	    {"create folder", "The folder could not be created."},
	    {"rename", "The file or folder could not be renamed."},
	    {"delete", "The file or folder could not be deleted."},
	    {"move", "The file or folder could not be moved."},
	    {"alias", "The alias could not be made."},
	    {"chat", "Your chat message was not sent."},
	    {"private message", "Your private message was not sent."},
	    {"post news", "Your news message was not posted."},
	    {"set name", "The server did not take your name."},
	    {"join chat", "Could not join the public chat."},
	    {"list news groups", "Could not list the newsgroups."},
	    {"list news", "Could not list the news messages."},
	    {"read news", "Could not read the news message."},
	};
	std::string what = "The server refused a command (" + failure.action + ").";
	for (const auto &w : kWhat)
		if (failure.action == w.action)
			what = w.what;
	return failure.reason.empty() ? what : what + "\n\n" + asSentence(failure.reason);
}

std::string asSentence(std::string text)
{
	if (!text.empty() && std::islower(static_cast<unsigned char>(text[0])))
		text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
	if (!text.empty() && text.back() != '.' && text.back() != '!' && text.back() != '?')
		text += '.';
	return text;
}
