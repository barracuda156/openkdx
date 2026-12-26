#pragma once

#include "ui.hpp"
#include "widgets/kdx_list.hpp"

#include <kdx/client.hpp>

#include <string>
#include <vector>

struct FileBrowser {
	explicit FileBrowser(kdx::Client &client);

	void apply(const kdx::DirListing &listing);
	void clear();

	void openPath(const std::string &path);
	void up();
	void refresh();
	void openSelected();
	void downloadSelected();

	kdx::Client &client;
	AG_Window *window;
	AG_Label *pathLabel;
	KdxList *list;

	std::string path;      // shown
	std::string requested; // last asked for
	std::vector<kdx::DirEntry> entries;

private:
	const kdx::DirEntry *selected() const;
	std::string childPath(const std::string &name) const;
};
