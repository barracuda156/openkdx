#include "chat_window.hpp"

#include <cstdlib>

// AG_Editable lays out its whole text on every draw.
constexpr std::size_t kMaxLines = 500;

ChatWindow::ChatWindow(kdx::Client &c) : client(c)
{
	auto [win, body] = makeWindow("Public Chat");
	window = win;

	AG_Box *frame = AG_BoxNewVert(body, AG_BOX_EXPAND | AG_BOX_SHADING);
	AG_SetPadding(frame, "1");
	log = makeTextbox(frame, AG_TEXTBOX_EXPAND | AG_TEXTBOX_MULTILINE | AG_TEXTBOX_WORDWRAP |
	                             AG_TEXTBOX_READONLY);

	AG_Box *row = makeButtonRow(body);
	input = makeTextbox(row, AG_TEXTBOX_HFILL);
	AG_SetEvent(input, "textbox-return", call<&ChatWindow::send>, "%p", this);
	makeButton(row, "Send", call<&ChatWindow::send>, this);
	row = makeButtonRow(body);
	makeButton(row, "Rooms...");
	makeButton(row, "Topic...");

	AG_WindowSetGeometry(window, 96, 342, 540, 260);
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
	lines_.push_back(printable(text));
	if (lines_.size() > kMaxLines)
		lines_.pop_front();

	std::string all;
	for (const std::string &l : lines_)
		all += l + "\n";
	// The last word of the buffer only wraps when a space follows it.
	all.back() = ' ';

	const AG_Editable *ed = log->ed;
	const bool atBottom = ed->y + ed->yVis >= ed->yMax;
	AG_TextboxSetString(log, all.c_str());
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
