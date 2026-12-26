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
	} commands[] = {
	    {"Commands", nullptr},
	    {"Connect...", call<&App::toggleConnection>},
	    {"Address Book", nullptr},
	    {"Messages", nullptr},
	    {"File Transfers", call<&App::showTransfers>},
	    {"File Browser", call<&App::showFileBrowser>},
	    {"Chat", call<&App::showChat>},
	    {"News", call<&App::showNews>},
	    {"User List", call<&App::showUserList>},
	    {"Exit", call<&App::quit>},
	};
	for (const auto &c : commands)
		makeButton(buttons, c.label, c.fn, &app);

	status = AG_LabelNewS(body, AG_LABEL_HFILL, "not connected");
	AG_WidgetCompileStyle(window); // the automatic height needs the fonts
	placeWindow(window, 10, 10, 162, -1);
}

void Toolbar::setStatus(const std::string &text)
{
	setLabel(status, text);
}
