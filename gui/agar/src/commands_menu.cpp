#include "app.hpp"

#include "widgets/kdx_menu.hpp"

#include <utility>
#include <vector>

static const char kAbout[] = "openkdx\n\n"
                             "A free, clean-room client for Haxial KDX servers.\n\n"
                             "The windows are drawn with the Agar toolkit.";

void App::showAbout()
{
	showMessage(kAbout);
}

void App::showCommands()
{
	std::vector<KdxMenuItem> items;
	if (linked()) {
		items.push_back({printable(sessionName_), nullptr, false});
		if (greeting.hasText())
			items.push_back({"Welcome Text", [this] { showAndFocus(greeting.window); }});
		items.push_back({"Disconnect", [this] { disconnect(); }});
	} else {
		items.push_back({"(not connected)", nullptr, false});
	}
	items.push_back({});
	const std::pair<const char *, void (App::*)()> windows[] = {
	    {"Connect...", &App::showConnect},
	    {"Address Book", &App::showAddressBook},
	    {"Messages", &App::showMessages},
	    {"File Transfers", &App::showTransfers},
	    {"File Browser", &App::showFileBrowser},
	    {"Chat", &App::showChat},
	    {"News", &App::showNews},
	    {"User List", &App::showUserList},
	};
	for (const auto &[label, show] : windows)
		items.push_back({label, [this, show = show] { (this->*show)(); }});
	items.push_back({});
	items.push_back({"About", [this] { showAbout(); }});
	items.push_back({"Exit", [this] { quit(); }});

	const AG_Widget *button = AGWIDGET(toolbar.commands);
	KdxMenuPopup(toolbar.commands, 0, button->h, std::move(items), button->w);
}
