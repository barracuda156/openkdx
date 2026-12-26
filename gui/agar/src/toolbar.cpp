#include "toolbar.hpp"

#include "app.hpp"

Toolbar::Toolbar(App &app)
{
	auto [win, body] = makeWindow("KDX", AG_WINDOW_MAIN | AG_WINDOW_NORESIZE);
	window = win;
	AG_SetPadding(body, "2");

	AG_Box *buttons = AG_BoxNewVert(body, AG_BOX_HFILL | AG_BOX_HOMOGENOUS);
	AG_BoxSetSpacing(buttons, 1);
	const struct {
		const char *label;
		AG_EventFn fn;
	} entries[] = {
	    {"Commands", call<&App::showCommands>},
	    {"Connect...", call<&App::showConnect>},
	    {"Address Book", call<&App::showAddressBook>},
	    {"Messages", call<&App::showMessages>},
	    {"File Transfers", call<&App::showTransfers>},
	    {"File Browser", call<&App::showFileBrowser>},
	    {"Chat", call<&App::showChat>},
	    {"News", call<&App::showNews>},
	    {"User List", call<&App::showUserList>},
	    {"Exit", call<&App::quit>},
	};
	for (const auto &c : entries) {
		AG_Button *b = makeButton(buttons, c.label, c.fn, &app);
		if (c.fn == call<&App::showCommands>)
			commands = b;
		if (c.fn == call<&App::showMessages>)
			messages = b;
	}

	status = KdxStatusLineNew(body);
	placeWindow(window, 10, 10, 162, -1);
}

void Toolbar::showStatus(bool connecting, int connections, int transfers)
{
	KdxStatusLineSet(status, connecting ? "connecting..." : "", connections, transfers);
}

void Toolbar::setUnread(int count)
{
	const std::string label = count > 0 ? "Messages (" + std::to_string(count) + ")" : "Messages";
	if (label != messages->label)
		AG_ButtonTextS(messages, label.c_str());
}
