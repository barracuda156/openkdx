#include "news_window.hpp"

NewsWindow::NewsWindow(kdx::Client &c) : client(c)
{
	auto [win, box] = makeWindow("KDX News");
	window = win;

	AG_Box *lists = AG_BoxNewHoriz(box, AG_BOX_HFILL | AG_BOX_HOMOGENOUS);
	AG_Box *left = AG_BoxNewVert(lists, AG_BOX_EXPAND);
	AG_LabelNewS(left, AG_LABEL_HFILL, "Newsgroups");
	groupList = KdxListNew(left);
	KdxListAddColumn(groupList, "Name", 150);
	KdxListAddColumn(groupList, "Msgs", 44);
	KdxListAddColumn(groupList, "Description", 0);
	AG_SetEvent(groupList, "list-selected", call<&NewsWindow::openGroup>, "%p", this);

	AG_Box *right = AG_BoxNewVert(lists, AG_BOX_EXPAND);
	AG_LabelNewS(right, AG_LABEL_HFILL, "Messages");
	messageList = KdxListNew(right);
	KdxListAddColumn(messageList, "Title", 0);
	KdxListAddColumn(messageList, "From", 80);
	AG_SetEvent(messageList, "list-selected", call<&NewsWindow::openMessage>, "%p", this);

	AG_LabelNewS(box, AG_LABEL_HFILL, "Body");
	body = makeTextView(box);

	AG_Box *row = makeButtonRow(box);
	makeButton(row, "Refresh", call<&NewsWindow::refresh>, this);
	makeButton(row, "Post...");

	placeWindow(window, 277, 17, 618, 418);
	// Agar adds up the widths of the two lists, but then makes them equal.
	AG_WindowSetMinSize(window, 520, window->hMin);
}

void NewsWindow::refresh()
{
	client.listNewsGroups();
	const int group = KdxListSelected(groupList);
	if (group != -1)
		client.listNews(groups[group].id);
}

void NewsWindow::openGroup()
{
	const int row = KdxListSelected(groupList);
	if (row != -1)
		client.listNews(groups[row].id);
}

void NewsWindow::openMessage()
{
	const int row = KdxListSelected(messageList);
	if (row != -1)
		client.readNews(messagesGroup, messages[row].id);
}

void NewsWindow::apply(const kdx::NewsGroupList &list)
{
	const int row = KdxListSelected(groupList);
	const std::uint32_t keep = row != -1 ? groups[row].id : 0;
	int selectedRow = -1;
	groups = list.groups;
	std::vector<KdxListRow> rows;
	for (const kdx::NewsGroup &g : groups) {
		if (row != -1 && g.id == keep)
			selectedRow = static_cast<int>(rows.size());
		rows.push_back({printable(g.name), std::to_string(g.messages), printable(g.description)});
	}
	KdxListSetRows(groupList, std::move(rows));
	if (selectedRow != -1) {
		KdxListSelect(groupList, selectedRow);
		return;
	}
	messages.clear();
	KdxListSetRows(messageList, {});
	setTextView(body, "");
	KdxListSelect(groupList, 0);
	openGroup();
}

void NewsWindow::apply(const kdx::NewsMessageList &list)
{
	const int group = KdxListSelected(groupList);
	if (group == -1 || groups[group].id != list.groupId)
		return;
	const bool refreshed = list.groupId == messagesGroup;
	const int row = KdxListSelected(messageList);
	const std::uint32_t keep = row != -1 ? messages[row].id : 0;
	int selectedRow = -1;
	messagesGroup = list.groupId;
	messages = list.messages;
	std::vector<KdxListRow> rows;
	for (const kdx::NewsMessage &m : messages) {
		if (refreshed && row != -1 && m.id == keep)
			selectedRow = static_cast<int>(rows.size());
		rows.push_back({printable(m.title), printable(m.from)});
	}
	KdxListSetRows(messageList, std::move(rows));
	if (!refreshed)
		KdxListScrollTo(messageList, 0);
	KdxListSelect(messageList, selectedRow);
	if (selectedRow == -1)
		setTextView(body, "");
}

void NewsWindow::apply(const kdx::NewsBody &b)
{
	const int row = KdxListSelected(messageList);
	if (row == -1 || b.groupId != messagesGroup || messages[row].id != b.id)
		return;
	setTextView(body, b.text);
	AG_TextboxSetCursorPos(body, 0);
}

void NewsWindow::apply(const kdx::NewsChanged &change)
{
	const int group = KdxListSelected(groupList);
	if (group != -1 && groups[group].id == change.groupId)
		refresh();
	else
		client.listNewsGroups();
}

void NewsWindow::clear()
{
	groups.clear();
	messages.clear();
	KdxListSetRows(groupList, {});
	KdxListSetRows(messageList, {});
	setTextView(body, "");
}

void NewsWindow::showFailure(const std::string &text)
{
	setTextView(body, text);
}
