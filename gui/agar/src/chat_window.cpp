#include "chat_window.hpp"

// AG_Editable lays out its whole text on every draw.
constexpr std::size_t kMaxLines = 500;

constexpr int kUsersWidth = 170;
constexpr int kInputRows = 3;

ChatWindow::ChatWindow(App &app, kdx::Client &c) : client(c)
{
	auto [win, body] = makeWindow("KDX Chat");
	window = win;

	AG_Box *panes = AG_BoxNewHoriz(body, AG_BOX_EXPAND);
	AG_Box *left = AG_BoxNewVert(panes, AG_BOX_EXPAND);
	log = makeTextView(left);

	AG_ObjectSetNameS(log, "chat-log"); // see kdx.css
	input = KdxTextInputNew(left, kInputRows);
	AG_SetEvent(input, "input-return", call<&ChatWindow::send>, "%p", this);

	AG_Box *right = AG_BoxNewVert(panes, AG_BOX_VFILL);
	AG_BoxSizeHint(right, kUsersWidth, -1);
	users.emplace(app, right);

	placeWindow(window, 96, 342, 600, 300);
}

void ChatWindow::setSessionName(const std::string &name)
{
	setCaption(window, name.empty() ? "KDX Chat" : "Chat: " + name);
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
	const std::string text = KdxTextInputText(input);
	if (text.find_first_not_of(' ') == std::string::npos)
		return;
	client.sendChat(text);
	KdxTextInputSetText(input, "");
}
