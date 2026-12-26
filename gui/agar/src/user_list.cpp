#include "user_list.hpp"

UserList::UserList()
{
	auto [win, body] = makeWindow("KDX User List");
	window = win;
	table = AG_TableNew(body, AG_TABLE_EXPAND);
	AG_TableSetSelectionMode(table, AG_TABLE_SEL_ROWS);
	AG_TableAddCol(table, "Name", nullptr, nullptr);
	AG_WindowSetGeometry(window, 1040, 40, 200, 260);
}

void UserList::apply(const kdx::UserListChanged &change)
{
	AG_TableBegin(table);
	for (const kdx::User &u : change.users)
		AG_TableAddRow(table, "%s", printable(u.name).c_str());
	AG_TableEnd(table);
	AG_Redraw(table);
}
