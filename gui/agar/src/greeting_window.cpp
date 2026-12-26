#include "greeting_window.hpp"

constexpr int kColumns = 64, kRows = 18;

GreetingWindow::GreetingWindow()
{
	auto [win, body] = makeWindow("");
	window = win;
	AG_SetPadding(body, "2 3 0 3");
	text = KdxTextPaneNew(body, kColumns, kRows);
	placeWindow(window, 180, 40, -1, -1);
	// The text wraps, so the window may be narrower than the 64 columns it opens with.
	AG_WindowSetMinSize(window, 200, 120);
}

void GreetingWindow::show(const std::string &connection, const std::string &greeting)
{
	setCaption(window, connection);
	KdxTextPaneSetText(text, greeting);
	hasText_ = !greeting.empty();
	// AG_WindowShow() asks for the focus; the request is put back as it was.
	AG_Window *keep = agWindowToFocus != nullptr ? agWindowToFocus : agWindowFocused;
	AG_WindowShow(window);
	agWindowToFocus = keep;
}

void GreetingWindow::clear()
{
	hasText_ = false;
	KdxTextPaneSetText(text, "");
	AG_WindowHide(window);
}
