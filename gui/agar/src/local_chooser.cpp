#include "local_chooser.hpp"

#include "app.hpp"
#include "icons.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#include <dirent.h>
#include <sys/stat.h>

constexpr int kWhereWidth = 330;

namespace {

std::string home()
{
	const char *h = std::getenv("HOME");
	return h != nullptr && h[0] == '/' ? h : "/";
}

std::string joined(const std::string &dir, const std::string &name)
{
	return dir == "/" ? "/" + name : dir + "/" + name;
}

// The folder as the user knows it: $HOME as "~", the start dropped if it is
// too long for width.
std::string shownFolder(const std::string &dir, AG_Font *font, int width)
{
	const std::string h = home();
	std::string s = dir;
	if (h != "/" && (dir == h || dir.compare(0, h.size() + 1, h + "/") == 0))
		s = "~" + dir.substr(h.size());
	s = printable(s);
	AG_PushTextState();
	AG_TextFont(font);
	const auto fits = [width](const std::string &text) {
		int w, hh;
		AG_TextSize(text.c_str(), &w, &hh);
		return w <= width;
	};
	std::size_t cut = 0;
	while (cut < s.size() && !fits(cut == 0 ? s : "..." + s.substr(cut))) {
		cut++;
		while (cut < s.size() && (static_cast<unsigned char>(s[cut]) & 0xc0) == 0x80)
			cut++;
	}
	AG_PopTextState();
	return cut == 0 ? s : "..." + s.substr(cut);
}

std::string lowered(std::string s)
{
	for (char &c : s)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

} // namespace

LocalChooser::LocalChooser(App &a) : app(a)
{
	auto [win, body] = makeWindow("KDX Upload");
	window = win;

	AG_Box *row = makeButtonRow(body);
	makeButton(row, "Parent", call<&LocalChooser::parent>, this);
	AG_Box *cell = AG_BoxNewHoriz(row, 0);
	AG_SetPadding(cell, "2 0 0 0");
	where = makeFormLabel(cell, "");

	list = KdxListNew(body);
	KdxListAddColumn(list, "Name", 0);
	KdxListAddColumn(list, "Size", 80);
	KdxListAddColumn(list, "Modified", 140);
	KdxListSetRowHeight(list, kFileIconSide + 2);
	folderIcon_ = KdxListAddIcon(list, makeFileIcon(FileIcon::Folder, false));
	fileIcon_ = KdxListAddIcon(list, makeFileIcon(FileIcon::File, false));
	AG_SetEvent(list, "list-activated", call<&LocalChooser::activate>, "%p", this);

	// In a box of its own, so that the list takes the free height.
	AG_Box *buttons = makeDialogButtonRow(AG_BoxNewHoriz(body, AG_BOX_HFILL));
	makeDialogButton(buttons, "Cancel", call<&LocalChooser::cancel>, this);
	makeDialogButton(buttons, "Upload", call<&LocalChooser::activate>, this, true);
	onKey<&LocalChooser::cancel>(window, body, AG_KEY_ESCAPE, this);

	placeWindow(window, 460, 240, 480, 380);
}

void LocalChooser::open(const std::string &destination, Choose choose)
{
	choose_ = std::move(choose);
	setCaption(window, "Upload into \"" + destination + "\"");
	if (folder.empty() || !show(folder))
		show(home());
	showAndFocus(window);
	AG_WidgetFocus(list);
}

bool LocalChooser::show(const std::string &dir)
{
	DIR *d = opendir(dir.c_str());
	if (d == nullptr) {
		app.showMessage("The folder \"" + shownFolder(dir, AGWIDGET_FONT(where), kWhereWidth) +
		                "\" cannot be read.\n\n" + asSentence(std::strerror(errno)));
		return false;
	}
	std::vector<Entry> found;
	while (const dirent *e = readdir(d)) {
		const std::string name = e->d_name;
		struct stat st;
		if (name.empty() || name[0] == '.' || stat(joined(dir, name).c_str(), &st) != 0)
			continue;
		const bool isDir = S_ISDIR(st.st_mode);
		if (isDir || S_ISREG(st.st_mode))
			found.push_back({name, isDir, isDir ? 0 : static_cast<std::uint64_t>(st.st_size),
			                 static_cast<std::int64_t>(st.st_mtime)});
	}
	closedir(d);
	std::sort(found.begin(), found.end(), [](const Entry &a, const Entry &b) {
		if (a.isDir != b.isDir)
			return a.isDir;
		return lowered(a.name) < lowered(b.name);
	});

	folder = dir;
	entries = std::move(found);
	std::vector<KdxListRow> rows;
	std::vector<KdxListLook> looks;
	for (const Entry &e : entries) {
		rows.push_back({printable(e.name), e.isDir ? "" : formatSize(e.size),
		                formatFileTime(e.modified)});
		KdxListLook look;
		look.icon = e.isDir ? folderIcon_ : fileIcon_;
		looks.push_back(look);
	}
	KdxListSetRows(list, std::move(rows), std::move(looks));
	KdxListScrollTo(list, 0);
	setLabel(where, shownFolder(dir, AGWIDGET_FONT(where), kWhereWidth));
	return true;
}

void LocalChooser::parent()
{
	const std::size_t slash = folder.rfind('/');
	if (slash != std::string::npos && folder != "/")
		show(slash == 0 ? "/" : folder.substr(0, slash));
}

// The Upload button, a double click and Return.
void LocalChooser::activate()
{
	const int row = KdxListSelected(list);
	if (row == -1)
		return;
	const Entry e = entries[row];
	const std::string path = joined(folder, e.name);
	if (e.isDir) {
		show(path);
		return;
	}
	AG_WindowHide(window);
	const Choose choose = std::move(choose_);
	choose_ = nullptr;
	if (choose)
		choose(path);
}

void LocalChooser::cancel()
{
	AG_WindowHide(window);
	choose_ = nullptr;
}
