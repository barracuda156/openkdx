#include "top_menu.hpp"

#include "app.hpp"
#ifdef __APPLE__
#include "platform/cocoa_menu.h"
#endif

#include <cstring>
#include <iterator>
#include <utility>

namespace {

struct Command {
	const char *menu;
	const char *title; // null for a separator
	char key;          // with Command; 0 for none
	void (App::*run)();
	bool (App::*enabled)() const;
	bool bound; // false where the focused text field takes the key itself
};

const Command kCommands[] = {
    {"File", "Connect...", 'k', &App::showConnect, nullptr, true},
    {"File", "Address Book", 'b', &App::showAddressBook, nullptr, true},
    {"File", nullptr, 0, nullptr, nullptr, false},
    {"File", "Disconnect", 0, &App::disconnect, &App::linked, false},
    {"File", nullptr, 0, nullptr, nullptr, false},
    {"File", "Close Window", 'w', &App::closeFocusedWindow, &App::canCloseFocusedWindow, true},
    {"Edit", "Cut", 'x', &App::editCut, nullptr, false},
    {"Edit", "Copy", 'c', &App::editCopy, nullptr, false},
    {"Edit", "Paste", 'v', &App::editPaste, nullptr, false},
    {"Edit", "Select All", 'a', &App::editSelectAll, nullptr, false},
    {"Window", "Messages", 0, &App::showMessages, nullptr, false},
    {"Window", "File Transfers", 't', &App::showTransfers, nullptr, true},
    {"Window", "File Browser", 'f', &App::showFileBrowser, nullptr, true},
    {"Window", "Chat", 0, &App::showChat, nullptr, false},
    {"Window", "News", 'n', &App::showNews, nullptr, true},
    {"Window", "User List", 'u', &App::showUserList, nullptr, true},
};
constexpr int kCount = static_cast<int>(std::size(kCommands));
constexpr int kAbout = kCount;

App *theApp;

void run(int command)
{
	if (theApp == nullptr)
		return;
	if (command == kAbout) {
		theApp->showAbout();
		return;
	}
	const Command &c = kCommands[command];
	if (c.enabled == nullptr || (theApp->*c.enabled)())
		(theApp->*c.run)();
}

// Agar's global keys call a function without arguments.
template <int I> void runAt()
{
	run(I);
}

template <std::size_t... I> void bindKeys(std::index_sequence<I...>)
{
	const auto bind = [](const Command &c, void (*fn)()) {
		if (c.bound)
			AG_BindGlobalKey(static_cast<AG_KeySym>(c.key), AGSI_WINCMD, fn);
	};
	(bind(kCommands[I], &runAt<static_cast<int>(I)>), ...);
}

} // namespace

void installTopMenu(App &app)
{
	theApp = &app;
	bindKeys(std::make_index_sequence<std::size(kCommands)>{});
#ifdef __APPLE__
	if (std::strcmp(agDriverOps->name, "cocoa") != 0)
		return;
	AG_BindGlobalKey(AG_KEY_H, AGSI_WINCMD, KdxCocoaHide);
	static KdxCocoaMenuItem items[kCount];
	for (int i = 0; i < kCount; i++)
		items[i] = {kCommands[i].menu, kCommands[i].title, kCommands[i].key, i};
	KdxCocoaInstallMenus(
	    items, kCount, kAbout, [](int command, void *) { run(command); },
	    [](int command, void *) -> int {
		    if (command == kAbout || theApp == nullptr)
			    return 1;
		    const Command &c = kCommands[command];
		    return c.enabled == nullptr || (theApp->*c.enabled)();
	    },
	    nullptr);
#endif
}
