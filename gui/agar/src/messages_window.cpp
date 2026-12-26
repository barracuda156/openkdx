#include "messages_window.hpp"

#include "app.hpp"

constexpr std::size_t kMaxLines = 500;

MessagesWindow::MessagesWindow(App &a, kdx::Client &c) : app(a), client(c)
{
	auto [win, body] = makeWindow("KDX Private Messages");
	window = win;

	AG_Box *panes = AG_BoxNewHoriz(body, AG_BOX_EXPAND);
	AG_Box *left = AG_BoxNewVert(panes, AG_BOX_VFILL);
	AG_BoxSizeHint(left, 170, -1);
	list = KdxListNew(left);
	KdxListAddColumn(list, "Name", 0);
	AG_SetEvent(list, "list-selected", call<&MessagesWindow::selectedByUser>, "%p", this);

	AG_Box *right = AG_BoxNewVert(panes, AG_BOX_EXPAND);
	log = makeTextView(right);
	AG_ObjectSetNameS(log, "chat-log"); // see kdx.css
	input = KdxTextInputNew(right, 2);
	AG_SetEvent(input, "input-return", call<&MessagesWindow::send>, "%p", this);

	placeWindow(window, 470, 560, 560, 300);
}

void MessagesWindow::show()
{
	showAndFocus(window);
	int index = current_;
	for (std::size_t i = 0; index == -1 && i < conversations_.size(); i++)
		if (conversations_[i].unread > 0)
			index = static_cast<int>(i);
	if (index == -1 && !conversations_.empty())
		index = 0;
	select(index);
	if (index != -1)
		AG_WidgetFocus(input);
}

void MessagesWindow::open(const kdx::User &user)
{
	const int index = conversationWith(user.id, user.name);
	showAndFocus(window);
	select(index);
	AG_WidgetFocus(input);
}

void MessagesWindow::apply(const kdx::PrivateMessage &message)
{
	const std::string name =
	    message.from.empty() ? "user " + std::to_string(message.userId) : message.from;
	const int index = conversationWith(message.userId, name);
	if (current_ == -1) {
		current_ = index;
		showLog();
	}
	addLine(index, name + ": " + message.text);
	if (index != current_ || !window->visible)
		conversations_[index].unread++;
	fillList();
}

void MessagesWindow::reset()
{
	conversations_.clear();
	current_ = -1;
	fillList();
	showLog();
}

int MessagesWindow::conversationWith(std::uint32_t userId, const std::string &name)
{
	for (std::size_t i = 0; i < conversations_.size(); i++) {
		if (conversations_[i].userId == userId) {
			if (!name.empty())
				conversations_[i].name = name;
			return static_cast<int>(i);
		}
	}
	conversations_.push_back({userId, name.empty() ? "user " + std::to_string(userId) : name,
	                          {}, 0});
	return static_cast<int>(conversations_.size()) - 1;
}

// Looked at while the window is open, so read.
void MessagesWindow::select(int index)
{
	current_ = index;
	if (index != -1 && window->visible)
		conversations_[index].unread = 0;
	fillList();
	showLog();
	AG_TextboxSetCursorPos(log, -1);
}

void MessagesWindow::selectedByUser()
{
	select(KdxListSelected(list));
}

void MessagesWindow::send()
{
	const std::string text = KdxTextInputText(input);
	if (current_ == -1 || text.find_first_not_of(' ') == std::string::npos)
		return;
	if (!app.connected()) {
		addLine(current_, "* not sent: not connected *");
		return;
	}
	client.sendPrivateMessage(conversations_[current_].userId, text);
	addLine(current_, "You: " + text);
	KdxTextInputSetText(input, "");
}

void MessagesWindow::addLine(int index, const std::string &line)
{
	std::deque<std::string> &lines = conversations_[index].lines;
	lines.push_back(line);
	if (lines.size() > kMaxLines)
		lines.pop_front();
	if (index != current_)
		return;
	const AG_Editable *ed = log->ed;
	const bool atBottom = ed->y + ed->yVis >= ed->yMax;
	showLog();
	if (atBottom)
		AG_TextboxSetCursorPos(log, -1);
}

void MessagesWindow::showLog()
{
	std::string all;
	if (current_ != -1)
		for (const std::string &l : conversations_[current_].lines)
			all += (all.empty() ? "" : "\n") + l;
	setTextView(log, all);
}

void MessagesWindow::fillList()
{
	std::vector<KdxListRow> rows;
	int unread = 0;
	for (const Conversation &c : conversations_) {
		unread += c.unread;
		rows.push_back({printable(c.unread > 0 ? c.name + " (" + std::to_string(c.unread) + ")"
		                                       : c.name)});
	}
	KdxListSetRows(list, std::move(rows));
	KdxListSelect(list, current_);
	app.toolbar.setUnread(unread);
}
