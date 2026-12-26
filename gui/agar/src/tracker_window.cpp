#include "tracker_window.hpp"

#include "app.hpp"
#include "widgets/kdx_menu.hpp"

#include <utility>

// Agar hides the window when the program ends, after this object is gone.
static TrackerWindow *live;

TrackerWindow::~TrackerWindow()
{
	live = nullptr;
}

TrackerWindow::TrackerWindow(App &a, kdx::Client &c) : app(a), client(c)
{
	live = this;
	auto [win, body] = makeWindow("KDX Tracker");
	window = win;

	AG_Box *top = AG_BoxNewVert(body, AG_BOX_HFILL);
	AG_BoxSizeHint(top, -1, 130);
	groups = KdxListNew(top);
	KdxListAddColumn(groups, "Count", 52);
	KdxListAddColumn(groups, "Group Name", 190);
	KdxListAddColumn(groups, "Description", 0);
	AG_SetEvent(groups, "list-selected", call<&TrackerWindow::groupSelected>, "%p", this);
	AG_SetEvent(groups, "list-context", [](AG_Event *event) {
		static_cast<TrackerWindow *>(AG_PTR(1))->showGroupMenu(AG_INT(2), AG_INT(3), AG_INT(4));
	}, "%p", this);

	servers = KdxListNew(body);
	KdxListAddColumn(servers, "Server Name", 200);
	KdxListAddColumn(servers, "Users", 48);
	KdxListAddColumn(servers, "Date Online", 132);
	KdxListAddColumn(servers, "Server Description", 0);
	AG_SetEvent(servers, "list-activated", call<&TrackerWindow::connectSelected>, "%p", this);
	AG_SetEvent(servers, "list-context", [](AG_Event *event) {
		static_cast<TrackerWindow *>(AG_PTR(1))->showServerMenu(AG_INT(2), AG_INT(3), AG_INT(4));
	}, "%p", this);

	AG_AddEvent(window, "window-hidden", [](AG_Event *) {
		if (live != nullptr)
			live->hidden();
	}, nullptr);
	placeWindow(window, 300, 120, 640, 420);
}

void TrackerWindow::open(const kdx::ConnectOptions &tracker, const std::string &name)
{
	if (link_ != Link::Idle)
		abandoned_++;
	tracker_ = tracker;
	name_ = name;
	group_.clear();
	groupItems.clear();
	serverItems.clear();
	KdxListSetRows(groups, {});
	KdxListSetRows(servers, {});
	setCaption(window, "Tracker: " + name);
	link_ = Link::Connecting;
	client.connect(tracker_);
	showAndFocus(window);
}

// The tracker need not keep a place for a window nobody looks at.
void TrackerWindow::hidden()
{
	if (link_ == Link::Idle)
		return;
	abandoned_++;
	link_ = Link::Idle;
	client.disconnect();
}

void TrackerWindow::apply(const kdx::Event &event)
{
	if (const auto *gone = std::get_if<kdx::Disconnected>(&event)) {
		if (abandoned_ > 0) {
			abandoned_--;
			return;
		}
		const bool listed = link_ == Link::Connected;
		link_ = Link::Idle;
		// A tracker that hangs up on an idle caller is asked again when needed.
		if (!listed)
			app.showMessage("Could not connect to the tracker " + name_ + ".\n\n" +
			                asSentence(gone->reason));
		return;
	}
	if (abandoned_ > 0)
		return;
	if (std::holds_alternative<kdx::Connected>(event)) {
		link_ = Link::Connected;
		client.listTrackerGroups();
		if (!group_.empty())
			client.listTrackerServers(group_);
	} else if (const auto *text = std::get_if<kdx::Greeting>(&event)) {
		app.greeting.show(name_, text->text);
	} else if (const auto *list = std::get_if<kdx::TrackerGroupList>(&event)) {
		fill(*list);
	} else if (const auto *list = std::get_if<kdx::TrackerServerList>(&event)) {
		fill(*list);
	}
}

void TrackerWindow::fill(const kdx::TrackerGroupList &list)
{
	if (!list.error.empty()) {
		app.showMessage("The groups of the tracker " + name_ + " could not be listed.\n\n" +
		                asSentence(list.error));
		return;
	}
	groupItems = list.groups;
	std::vector<KdxListRow> rows;
	int selected = -1;
	for (const kdx::TrackerGroup &g : groupItems) {
		if (g.name == group_)
			selected = static_cast<int>(rows.size());
		rows.push_back({std::to_string(g.servers), printable(g.name), printable(g.description)});
	}
	KdxListSetRows(groups, std::move(rows));
	KdxListSelect(groups, selected);
}

void TrackerWindow::fill(const kdx::TrackerServerList &list)
{
	if (list.group != group_)
		return;
	if (!list.error.empty()) {
		app.showMessage("The servers of the group \"" + printable(group_) +
		                "\" could not be listed.\n\n" + asSentence(list.error));
		return;
	}
	serverItems = list.servers;
	std::vector<KdxListRow> rows;
	for (const kdx::TrackerServer &s : serverItems)
		rows.push_back({printable(s.name), std::to_string(s.users), formatFileTime(s.online),
		                printable(s.description)});
	KdxListSetRows(servers, std::move(rows));
	KdxListScrollTo(servers, 0);
}

void TrackerWindow::groupSelected()
{
	const int row = KdxListSelected(groups);
	if (row == -1)
		return;
	group_ = groupItems[row].name;
	serverItems.clear();
	KdxListSetRows(servers, {});
	if (link_ == Link::Connected)
		client.listTrackerServers(group_);
	else
		refresh();
}

// Asks again for what is shown, over a new connection if the old one is gone.
void TrackerWindow::refresh()
{
	if (link_ == Link::Idle) {
		link_ = Link::Connecting;
		client.connect(tracker_);
	} else if (link_ == Link::Connected) {
		client.listTrackerGroups();
		if (!group_.empty())
			client.listTrackerServers(group_);
	}
}

void TrackerWindow::connectSelected()
{
	const int row = KdxListSelected(servers);
	if (row != -1)
		app.connectToListed(serverItems[row]);
}

void TrackerWindow::showGroupMenu(int, int x, int y)
{
	KdxMenuPopup(groups, x, y, {{"Refresh", [this] { refresh(); }}});
}

void TrackerWindow::showServerMenu(int row, int x, int y)
{
	std::vector<KdxMenuItem> items;
	if (row != -1) {
		const kdx::TrackerServer server = serverItems[row];
		items.push_back({"Connect", [this, server] { app.connectToListed(server); }});
		items.push_back({"Connect...", [this, server] { app.openListedInConnect(server); }});
		items.push_back({"Add Bookmark...", [this, server] { app.bookmarkListed(server); }});
		items.push_back({});
	}
	items.push_back({"Refresh", [this] { refresh(); }});
	KdxMenuPopup(servers, x, y, std::move(items));
}
