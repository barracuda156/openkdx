#pragma once

#include "ui.hpp"
#include "widgets/kdx_list.hpp"

#include <kdx/client.hpp>

#include <string>
#include <vector>

class App;

// A tracker's groups and, under them, the servers of the selected group, as
// the original shows them. The window has a connection of its own, which
// lasts while it is shown. A double click on a server connects to it.
struct TrackerWindow {
	TrackerWindow(App &app, kdx::Client &client);
	~TrackerWindow();
	TrackerWindow(const TrackerWindow &) = delete;
	TrackerWindow &operator=(const TrackerWindow &) = delete;

	void open(const kdx::ConnectOptions &tracker, const std::string &name);
	void apply(const kdx::Event &event);

	App &app;
	kdx::Client &client;
	AG_Window *window;
	KdxList *groups;
	KdxList *servers;
	std::vector<kdx::TrackerGroup> groupItems;
	std::vector<kdx::TrackerServer> serverItems;

private:
	enum class Link { Idle, Connecting, Connected };

	void hidden();
	void groupSelected();
	void connectSelected();
	void refresh();
	void showGroupMenu(int row, int x, int y);
	void showServerMenu(int row, int x, int y);
	void fill(const kdx::TrackerGroupList &list);
	void fill(const kdx::TrackerServerList &list);

	kdx::ConnectOptions tracker_;
	std::string name_;
	std::string group_; // the one whose servers are shown or asked for
	Link link_ = Link::Idle;
	// Sessions given up whose Disconnected has not arrived yet, as in App.
	int abandoned_ = 0;
};
