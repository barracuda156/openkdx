#pragma once

#include "icons.hpp"
#include "ui.hpp"
#include "widgets/kdx_list.hpp"
#include "widgets/kdx_popup_button.hpp"

#include <kdx/client.hpp>

#include <optional>
#include <string>
#include <vector>

class App;

// "KDX File Browser", or "Files @ NAME" while connected: one folder of the
// server under a row of controls. The other commands are on the context menu.
struct FileBrowser {
	FileBrowser(App &app, kdx::Client &client);

	void apply(const kdx::DirListing &listing);
	// Forgets the session's folders and its name.
	void clear();
	void setSessionName(const std::string &name);

	void openPath(const kdx::Path &path);
	void parent();
	void refresh();
	// A folder opens, a file downloads.
	void openSelected();
	void downloadSelected();
	void upload();

	// The folder's shown name, or the connection's for the root.
	std::string folderTitle(const kdx::Path &folder) const;

	kdx::Client &client;
	App &app;
	AG_Window *window;
	KdxPopupButton *pathPopup;
	AG_Label *count;
	KdxList *list;

	std::optional<kdx::Path> path;      // shown
	std::optional<kdx::Path> requested; // last asked for
	std::vector<kdx::DirEntry> entries;

private:
	// An item chosen with "Select for Move/Alias".
	struct Marked {
		kdx::Path folder;
		std::string name;
		bool isDir;
	};

	std::string sessionName_;
	std::optional<Marked> marked_;
	std::string selectAfter_; // a name to select when it comes in the next listing
	int icons_[4][2];         // list icons by FileIcon and alias

	const kdx::DirEntry *selected() const;
	kdx::Path childPath(const std::string &name) const;
	void showPathMenu();
	void showContextMenu(int row, int x, int y);
	void download(const kdx::Path &folder, const kdx::DirEntry &entry);
	void rename(const kdx::Path &folder, const kdx::DirEntry &entry);
	void createFolder(const kdx::Path &folder);
	void remove(const kdx::Path &folder, const kdx::DirEntry &entry);
	void uploadInto(const kdx::Path &folder);
	bool canMoveInto(const kdx::Path &folder) const;
	bool canAliasInto(const kdx::Path &folder) const;
};

// Folders whose name ends in " [UL]" take uploads and those that end in
// " [DB]" are drop boxes. They are shown without the mark.
FileIcon iconOf(const kdx::DirEntry &entry);
std::string shownName(const kdx::DirEntry &entry);
std::string shownFolderName(const std::string &name);
// A new name for the entry that keeps the mark of its kind.
std::string markedName(const kdx::DirEntry &entry, const std::string &name);
std::string formatFileTime(std::int64_t unixTime);
