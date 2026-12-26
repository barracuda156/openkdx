#include "chat_window.hpp"

#include <cstdlib>

// AG_Editable lays out its whole text on every draw.
constexpr std::size_t kMaxLines = 500;

ChatWindow::ChatWindow(kdx::Client &c) : client(c)
{
	auto [win, body] = makeWindow("Public Chat");
	window = win;

	log = makeTextView(body);

	AG_Box *row = makeButtonRow(body);
	input = makeTextbox(row, AG_TEXTBOX_HFILL);
	AG_SetEvent(input, "textbox-return", call<&ChatWindow::send>, "%p", this);
	makeButton(row, "Send", call<&ChatWindow::send>, this);
	row = makeButtonRow(body);
	makeButton(row, "Rooms...");
	makeButton(row, "Topic...");

	placeWindow(window, 96, 342, 540, 260);
}

void ChatWindow::apply(const kdx::ChatLine &line)
{
	if (line.from.empty())
		addNotice(line.text);
	else
		addLine(line.from + ": " + line.text);
}

void ChatWindow::addNotice(const std::string &text)
{
	addLine("* " + text + " *");
}

void ChatWindow::addLine(const std::string &text)
{
	lines_.push_back(text);
	if (lines_.size() > kMaxLines)
		lines_.pop_front();

	std::string all;
	for (const std::string &l : lines_)
		all += (all.empty() ? "" : "\n") + l;

	const AG_Editable *ed = log->ed;
	const bool atBottom = ed->y + ed->yVis >= ed->yMax;
	setTextView(log, all);
	if (atBottom)
		AG_TextboxSetCursorPos(log, -1);
}

void ChatWindow::send()
{
	char *text = AG_TextboxDupString(input);
	if (text != nullptr && text[0] != '\0') {
		client.sendChat(text);
		AG_TextboxClearString(input);
	}
	std::free(text);
}
