#include "file_browser.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

static std::string formatSize(std::uint64_t bytes)
{
	static const char units[] = "BKMGTPE";
	double value = static_cast<double>(bytes);
	int unit = 0;
	while (value >= 1024 && units[unit + 1] != '\0') {
		value /= 1024;
		unit++;
	}
	char buf[32];
	std::snprintf(buf, sizeof(buf), unit == 0 ? "%.0f%c" : "%.1f%c", value, units[unit]);
	return buf;
}

static std::string formatTime(std::int64_t unixTime)
{
	const std::time_t t = static_cast<std::time_t>(unixTime);
	std::tm tm{};
	char buf[32];
	if (localtime_r(&t, &tm) == nullptr ||
	    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm) == 0)
		return "";
	return buf;
}

FileBrowser::FileBrowser(kdx::Client &c) : client(c)
{
	auto [win, body] = makeWindow("KDX File Browser");
	window = win;

	pathLabel = AG_LabelNewS(body, AG_LABEL_HFILL, "");
	list = KdxListNew(body);
	KdxListAddColumn(list, "Name", 0);
	KdxListAddColumn(list, "Size", 100);
	KdxListAddColumn(list, "Modified", 187);
	AG_SetEvent(list, "list-activated", call<&FileBrowser::openSelected>, "%p", this);

	AG_Box *row = makeButtonRow(body);
	makeButton(row, "Up", call<&FileBrowser::up>, this);
	makeButton(row, "Refresh", call<&FileBrowser::refresh>, this);
	makeButton(row, "Open", call<&FileBrowser::openSelected>, this);
	makeButton(row, "Download", call<&FileBrowser::downloadSelected>, this);
	makeButton(row, "Upload");
	row = makeButtonRow(body);
	for (const char *label :
	     {"New Folder", "Rename", "Delete", "Search...", "Get Info", "Move...", "Alias..."})
		makeButton(row, label);
	makeButton(makeButtonRow(body), "Launch");

	AG_WindowSetGeometry(window, 443, 262, 568, 418);
}

void FileBrowser::openPath(const std::string &p)
{
	requested = p;
	client.listDir(p);
}

void FileBrowser::up()
{
	if (path.size() > 1)
		openPath(path.substr(0, std::max<std::size_t>(path.rfind('/'), 1)));
}

void FileBrowser::refresh()
{
	if (!path.empty())
		openPath(path);
}

void FileBrowser::openSelected()
{
	const kdx::DirEntry *e = selected();
	if (e != nullptr && e->isDir)
		openPath(childPath(e->name));
}

void FileBrowser::downloadSelected()
{
	const kdx::DirEntry *e = selected();
	if (e != nullptr && !e->isDir)
		client.download(childPath(e->name));
}

void FileBrowser::apply(const kdx::DirListing &listing)
{
	if (listing.path != requested)
		return;
	if (!listing.error.empty()) {
		setLabel(pathLabel, listing.path + ": " + listing.error);
		return;
	}
	const bool refreshed = listing.path == path;
	const bool reselect = refreshed && selected() != nullptr;
	const std::string keep = reselect ? selected()->name : "";
	path = listing.path;
	entries = listing.entries;
	setLabel(pathLabel, path);

	std::vector<KdxListRow> rows;
	rows.reserve(entries.size());
	int selectedRow = -1;
	for (const kdx::DirEntry &e : entries) {
		if (reselect && e.name == keep)
			selectedRow = static_cast<int>(rows.size());
		rows.push_back({printable((e.isDir ? "> " : "") + e.name),
		                e.isDir ? "" : formatSize(e.size), formatTime(e.modified)});
	}
	KdxListSetRows(list, std::move(rows));
	if (!refreshed)
		KdxListScrollTo(list, 0);
	KdxListSelect(list, selectedRow);
}

void FileBrowser::clear()
{
	path.clear();
	requested.clear();
	entries.clear();
	setLabel(pathLabel, "");
	KdxListSetRows(list, {});
}

const kdx::DirEntry *FileBrowser::selected() const
{
	const int row = KdxListSelected(list);
	return row != -1 ? &entries[row] : nullptr;
}

std::string FileBrowser::childPath(const std::string &name) const
{
	return (path == "/" ? "" : path) + "/" + name;
}
