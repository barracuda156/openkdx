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
}

void NewsWindow::openGroup()
{
	const int row = KdxListSelected(groupList);
	if (row != -1)
		client.listNews(groups[row].name);
}

void NewsWindow::openMessage()
{
	const int group = KdxListSelected(groupList), row = KdxListSelected(messageList);
	if (group != -1 && row != -1)
		client.readNews(groups[group].name, messages[row].id);
}

void NewsWindow::apply(const kdx::NewsGroupList &list)
{
	clear();
	groups = list.groups;
	std::vector<KdxListRow> rows;
	for (const kdx::NewsGroup &g : groups)
		rows.push_back({printable(g.name), std::to_string(g.messages), printable(g.description)});
	KdxListSetRows(groupList, std::move(rows));
	KdxListSelect(groupList, 0);
	openGroup();
}

void NewsWindow::apply(const kdx::NewsMessageList &list)
{
	const int group = KdxListSelected(groupList);
	if (group == -1 || groups[group].name != list.group)
		return;
	messages = list.messages;
	std::vector<KdxListRow> rows;
	for (const kdx::NewsMessage &m : messages)
		rows.push_back({printable(m.title), printable(m.from)});
	KdxListSetRows(messageList, std::move(rows));
	KdxListScrollTo(messageList, 0);
	setTextView(body, "");
}

void NewsWindow::apply(const kdx::NewsBody &b)
{
	const int group = KdxListSelected(groupList), row = KdxListSelected(messageList);
	if (group == -1 || row == -1 || groups[group].name != b.group || messages[row].id != b.id)
		return;
	setTextView(body, b.text);
	AG_TextboxSetCursorPos(body, 0);
}

void NewsWindow::clear()
{
	groups.clear();
	messages.clear();
	KdxListSetRows(groupList, {});
	KdxListSetRows(messageList, {});
	setTextView(body, "");
}
