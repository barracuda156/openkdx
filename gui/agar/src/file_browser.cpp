#include "file_browser.hpp"

#include "app.hpp"
#include "widgets/kdx_menu.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <utility>

#include <sys/stat.h>

namespace {

const char *const kUploadMark = " [UL]";
const char *const kDropBoxMark = " [DB]";

bool endsWith(const std::string &s, const char *tail)
{
	const std::string t = tail;
	return s.size() > t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}

// At most max characters, for a name inside a menu item.
std::string shortened(const std::string &text, std::size_t max)
{
	std::size_t chars = 0;
	for (std::size_t i = 0; i < text.size(); i++) {
		if ((static_cast<unsigned char>(text[i]) & 0xc0) == 0x80)
			continue;
		if (chars++ == max)
			return text.substr(0, i) + "...";
	}
	return text;
}

// $HOME/Downloads, made if it is missing, or the current folder without HOME.
std::string downloadFolder()
{
	const char *home = std::getenv("HOME");
	if (home == nullptr || home[0] == '\0')
		return ".";
	const std::string folder = std::string(home) + "/Downloads";
	mkdir(folder.c_str(), 0755);
	return folder;
}

// The system's clipboard where the driver has one, else Agar's own, which
// text fields paste from.
void copyToClipboard(void *widget, const std::string &text)
{
	AG_Driver *drv = AGWIDGET(widget)->drv;
	AG_DriverClass *ops = AGDRIVER_CLASS(drv);
	if (agClipboardIntegration && ops->setClipboardText != nullptr) {
		ops->setClipboardText(drv, text.c_str());
		return;
	}
	AG_Size length = 0;
	AG_Char *chars = AG_ImportUnicode("UTF-8", text.c_str(), &length, nullptr);
	if (chars == nullptr)
		return;
	AG_EditableClipboard &clipboard = agEditableClipbrd;
	AG_MutexLock(&clipboard.lock);
	std::free(clipboard.s);
	clipboard.s = chars;
	clipboard.len = length;
	std::snprintf(clipboard.encoding, sizeof clipboard.encoding, "UTF-8");
	AG_MutexUnlock(&clipboard.lock);
}

KdxMenuItem menuItem(const std::string &label, std::function<void()> action, bool enabled = true)
{
	KdxMenuItem item;
	item.label = label;
	item.action = std::move(action);
	item.enabled = enabled;
	return item;
}

bool isInside(const kdx::Path &folder, const kdx::Path &ancestor)
{
	return folder.size() >= ancestor.size() &&
	       std::equal(ancestor.begin(), ancestor.end(), folder.begin());
}

} // namespace

std::string shownFolderName(const std::string &name)
{
	const std::string shown = kdx::displayName(name);
	for (const char *mark : {kUploadMark, kDropBoxMark})
		if (endsWith(shown, mark))
			return shown.substr(0, shown.size() - std::strlen(mark));
	return shown;
}

FileIcon iconOf(const kdx::DirEntry &entry)
{
	if (!entry.isDir)
		return FileIcon::File;
	if (endsWith(entry.name, kUploadMark))
		return FileIcon::UploadFolder;
	if (endsWith(entry.name, kDropBoxMark))
		return FileIcon::DropBox;
	return FileIcon::Folder;
}

std::string shownName(const kdx::DirEntry &entry)
{
	return entry.isDir ? shownFolderName(entry.name) : kdx::displayName(entry.name);
}

std::string markedName(const kdx::DirEntry &entry, const std::string &name)
{
	const FileIcon kind = iconOf(entry);
	const char *mark = kind == FileIcon::UploadFolder ? kUploadMark
	                   : kind == FileIcon::DropBox    ? kDropBoxMark
	                                                  : nullptr;
	return mark != nullptr && !endsWith(name, mark) ? name + mark : name;
}

std::string formatFileTime(std::int64_t unixTime)
{
	const std::time_t t = static_cast<std::time_t>(unixTime);
	std::tm tm{};
	char buf[32];
	if (unixTime == 0 || localtime_r(&t, &tm) == nullptr ||
	    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm) == 0)
		return "";
	return buf;
}

FileBrowser::FileBrowser(App &a, kdx::Client &c) : client(c), app(a)
{
	auto [win, body] = makeWindow("KDX File Browser");
	window = win;

	AG_Box *row = makeButtonRow(body);
	makeButton(row, "Parent", call<&FileBrowser::parent>, this);
	makeButton(row, "Refresh", call<&FileBrowser::refresh>, this);
	pathPopup = KdxPopupButtonNew(row);
	AG_SetEvent(pathPopup, "popup-pressed", call<&FileBrowser::showPathMenu>, "%p", this);
	// Level with the text of the buttons.
	AG_Box *cell = AG_BoxNewHoriz(row, 0);
	AG_SetPadding(cell, "2 0 0 0");
	count = makeFormLabel(cell, "");
	makeButton(row, "Download", call<&FileBrowser::downloadSelected>, this);
	makeButton(row, "Upload", call<&FileBrowser::upload>, this);

	list = KdxListNew(body);
	KdxListAddColumn(list, "Name", 0);
	KdxListAddColumn(list, "Size", 80);
	KdxListAddColumn(list, "Modified", 140);
	KdxListSetRowHeight(list, kFileIconSide + 2);
	for (FileIcon kind :
	     {FileIcon::Folder, FileIcon::UploadFolder, FileIcon::DropBox, FileIcon::File})
		for (int alias = 0; alias < 2; alias++)
			icons_[static_cast<int>(kind)][alias] =
			    KdxListAddIcon(list, makeFileIcon(kind, alias != 0));
	AG_SetEvent(list, "list-activated", call<&FileBrowser::openSelected>, "%p", this);
	AG_SetEvent(list, "list-context", [](AG_Event *event) {
		static_cast<FileBrowser *>(AG_PTR(1))->showContextMenu(AG_INT(2), AG_INT(3), AG_INT(4));
	}, "%p", this);

	placeWindow(window, 443, 262, 568, 418);
}

void FileBrowser::setSessionName(const std::string &name)
{
	sessionName_ = name;
	setCaption(window, name.empty() ? "KDX File Browser" : "Files @ " + name);
	if (path)
		KdxPopupButtonSetText(pathPopup, printable(folderTitle(*path)));
}

std::string FileBrowser::folderTitle(const kdx::Path &folder) const
{
	if (!folder.empty())
		return shownFolderName(folder.back());
	return sessionName_.empty() ? "/" : sessionName_;
}

void FileBrowser::openPath(const kdx::Path &p)
{
	requested = p;
	client.listDir(p);
}

void FileBrowser::parent()
{
	if (path && !path->empty())
		openPath(kdx::Path(path->begin(), path->end() - 1));
}

void FileBrowser::refresh()
{
	if (path)
		openPath(*path);
}

void FileBrowser::openSelected()
{
	const kdx::DirEntry *e = selected();
	if (e == nullptr)
		return;
	if (e->isDir)
		openPath(childPath(e->name));
	else
		download(*path, *e);
}

void FileBrowser::downloadSelected()
{
	const kdx::DirEntry *e = selected();
	if (e != nullptr && !e->isDir)
		download(*path, *e);
}

void FileBrowser::upload()
{
	if (path)
		uploadInto(*path);
}

void FileBrowser::apply(const kdx::DirListing &listing)
{
	if (listing.path != requested)
		return;
	if (!listing.error.empty()) {
		requested = path;
		app.showMessage("The folder \"" + folderTitle(listing.path) + "\" could not be opened.\n\n" +
		                asSentence(listing.error));
		return;
	}
	const bool refreshed = listing.path == path;
	std::string keep = selectAfter_;
	if (keep.empty() && refreshed && selected() != nullptr)
		keep = selected()->name;
	selectAfter_.clear();
	path = listing.path;
	entries = listing.entries;

	std::vector<KdxListRow> rows;
	std::vector<KdxListLook> looks;
	rows.reserve(entries.size());
	looks.reserve(entries.size());
	int selectedRow = -1;
	for (const kdx::DirEntry &e : entries) {
		if (!keep.empty() && e.name == keep)
			selectedRow = static_cast<int>(rows.size());
		rows.push_back({printable(shownName(e)), e.isDir ? "" : formatSize(e.size),
		                formatFileTime(e.modified)});
		KdxListLook look;
		look.icon = icons_[static_cast<int>(iconOf(e))][e.isAlias ? 1 : 0];
		looks.push_back(look);
	}
	KdxListSetRows(list, std::move(rows), std::move(looks));
	if (!refreshed)
		KdxListScrollTo(list, 0);
	KdxListSelect(list, selectedRow);
	setLabel(count, "[" + std::to_string(entries.size()) + "]");
	KdxPopupButtonSetText(pathPopup, printable(folderTitle(*path)));
}

void FileBrowser::clear()
{
	path.reset();
	requested.reset();
	entries.clear();
	marked_.reset();
	selectAfter_.clear();
	setLabel(count, "");
	KdxPopupButtonSetText(pathPopup, "");
	KdxListSetRows(list, {});
	setSessionName("");
}

const kdx::DirEntry *FileBrowser::selected() const
{
	const int row = KdxListSelected(list);
	return row != -1 ? &entries[row] : nullptr;
}

// Only while entries are shown, so path is set.
kdx::Path FileBrowser::childPath(const std::string &name) const
{
	kdx::Path child = *path;
	child.push_back(name);
	return child;
}

void FileBrowser::showPathMenu()
{
	if (!path)
		return;
	std::vector<KdxMenuItem> items;
	for (std::size_t n = path->size() + 1; n-- > 0;) {
		const kdx::Path folder(path->begin(), path->begin() + n);
		KdxMenuItem item = menuItem(printable(folderTitle(folder)), [this, folder] {
			openPath(folder);
		});
		item.checked = n == path->size();
		items.push_back(std::move(item));
	}
	KdxMenuPopup(pathPopup, 0, AGWIDGET(pathPopup)->h, std::move(items));
}

void FileBrowser::showContextMenu(int row, int x, int y)
{
	if (!path)
		return;
	const kdx::Path folder = *path;
	const std::string here = "\"" + printable(shortened(folderTitle(folder), 32)) + "\"";
	std::vector<KdxMenuItem> items;
	if (row != -1) {
		const kdx::DirEntry entry = entries[row];
		kdx::Path item = folder;
		item.push_back(entry.name);
		items.push_back(menuItem("Get Info", [this, item] { client.getInfo(item); }));
		items.push_back(menuItem("Copy Name To Clipboard",
		                         [this, entry] { copyToClipboard(list, shownName(entry)); }));
		if (entry.isDir)
			items.push_back(menuItem("Open", [this, item] { openPath(item); }));
		else
			items.push_back(
			    menuItem("Download", [this, folder, entry] { download(folder, entry); }));
		items.push_back(menuItem("Rename...", [this, folder, entry] { rename(folder, entry); }));
		items.push_back(KdxMenuItem());
		items.push_back(menuItem("Select for Move/Alias", [this, folder, entry] {
			marked_ = Marked{folder, entry.name, entry.isDir};
		}));
	}
	items.push_back(menuItem("Move into " + here, [this, folder] {
		if (!marked_)
			return;
		client.move(marked_->folder, {marked_->name}, folder);
		selectAfter_ = marked_->name;
		marked_.reset();
	}, canMoveInto(folder)));
	items.push_back(menuItem("Alias into " + here, [this, folder] {
		if (!marked_)
			return;
		client.alias(marked_->folder, {marked_->name}, folder);
		selectAfter_ = marked_->name;
	}, canAliasInto(folder)));
	items.push_back(menuItem("Upload into " + here + "...", [this, folder] { uploadInto(folder); }));
	items.push_back(KdxMenuItem());
	items.push_back(menuItem("Refresh Folder", [this, folder] { openPath(folder); }));
	items.push_back(menuItem("Create Folder...", [this, folder] { createFolder(folder); }));
	if (row != -1) {
		const kdx::DirEntry entry = entries[row];
		items.push_back(KdxMenuItem());
		items.push_back(menuItem("Delete", [this, folder, entry] { remove(folder, entry); }));
	}
	KdxMenuPopup(list, x, y, std::move(items));
}

// Not where it is, nor into itself.
bool FileBrowser::canMoveInto(const kdx::Path &folder) const
{
	return canAliasInto(folder) && marked_->folder != folder;
}

bool FileBrowser::canAliasInto(const kdx::Path &folder) const
{
	if (!marked_)
		return false;
	kdx::Path item = marked_->folder;
	item.push_back(marked_->name);
	return !(marked_->isDir && isInside(folder, item));
}

void FileBrowser::download(const kdx::Path &folder, const kdx::DirEntry &entry)
{
	kdx::Path file = folder;
	file.push_back(entry.name);
	client.download(file, downloadFolder() + "/" + kdx::localFileName(entry.name));
}

void FileBrowser::rename(const kdx::Path &folder, const kdx::DirEntry &entry)
{
	app.prompt.ask("Rename", "Name:", shownName(entry), "Rename",
	               [this, folder, entry](const std::string &typed) {
		if (typed.find_first_not_of(' ') == std::string::npos) {
			app.showMessage("Type a name.");
			return false;
		}
		const std::string name = markedName(entry, typed);
		if (name != kdx::displayName(entry.name)) {
			kdx::Path item = folder;
			item.push_back(entry.name);
			client.rename(item, name);
			selectAfter_ = name;
		}
		return true;
	});
}

void FileBrowser::createFolder(const kdx::Path &folder)
{
	app.prompt.ask("Create Folder", "Name:", "", "Create",
	               [this, folder](const std::string &typed) {
		if (typed.find_first_not_of(' ') == std::string::npos) {
			app.showMessage("Type a name for the folder.");
			return false;
		}
		client.createFolder(folder, typed);
		selectAfter_ = typed;
		return true;
	});
}

void FileBrowser::remove(const kdx::Path &folder, const kdx::DirEntry &entry)
{
	const std::string name = "\"" + shownName(entry) + "\"";
	app.confirm.ask(entry.isDir ? "Delete the folder " + name + " and everything in it?"
	                            : "Delete " + name + "?",
	                "Delete", [this, folder, entry] {
		client.moveToTrash(folder, {entry.name});
		if (marked_ && marked_->folder == folder && marked_->name == entry.name)
			marked_.reset();
	});
}

void FileBrowser::uploadInto(const kdx::Path &folder)
{
	app.localChooser.open(folderTitle(folder),
	                      [this, folder](const std::string &file) { client.upload(file, folder); });
}
