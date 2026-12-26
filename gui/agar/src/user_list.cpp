#include "user_list.hpp"

UserList::UserList()
{
	auto [win, body] = makeWindow("KDX User List");
	window = win;
	list = KdxListNew(body);
	KdxListAddColumn(list, "Name", 0);
	AG_WindowSetGeometry(window, 1040, 40, 200, 260);
}

void UserList::apply(const kdx::UserListChanged &change)
{
	const int row = KdxListSelected(list);
	const auto keep = row != -1 ? shown[row].id : 0;
	int selectedRow = -1;
	shown = change.users;

	std::vector<KdxListRow> rows;
	for (const kdx::User &u : shown) {
		if (row != -1 && u.id == keep)
			selectedRow = static_cast<int>(rows.size());
		rows.push_back({printable(u.name)});
	}
	KdxListSetRows(list, std::move(rows));
	KdxListSelect(list, selectedRow);
}
