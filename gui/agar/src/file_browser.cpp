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
	table = AG_TableNew(body, AG_TABLE_EXPAND);
	AG_TableSetSelectionMode(table, AG_TABLE_SEL_ROWS);
	AG_TableAddCol(table, "Name", "240 px", nullptr);
	AG_TableAddCol(table, "Size", "100 px", nullptr);
	AG_TableAddCol(table, "Modified", nullptr, nullptr);
	AG_TableSetFn(table, AG_TABLE_FN_ROW_DBLCLICK, call<&FileBrowser::openSelected>, "%p", this);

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
	if (listing.path != path)
		AG_TableDeselectAllRows(table);
	path = listing.path;
	entries = listing.entries;
	setLabel(pathLabel, path);
	AG_TableBegin(table);
	for (const kdx::DirEntry &e : entries)
		AG_TableAddRow(table, "%s:%s:%s",
		               printable((e.isDir ? "> " : "") + e.name).c_str(),
		               e.isDir ? "" : formatSize(e.size).c_str(),
		               formatTime(e.modified).c_str());
	AG_TableEnd(table);
	AG_Redraw(table);
}

void FileBrowser::clear()
{
	path.clear();
	requested.clear();
	entries.clear();
	setLabel(pathLabel, "");
	AG_TableBegin(table);
	AG_TableEnd(table);
	AG_Redraw(table);
}

const kdx::DirEntry *FileBrowser::selected() const
{
	for (std::size_t i = 0; i < entries.size(); i++)
		if (AG_TableRowSelected(table, static_cast<int>(i)))
			return &entries[i];
	return nullptr;
}

std::string FileBrowser::childPath(const std::string &name) const
{
	return (path == "/" ? "" : path) + "/" + name;
}
