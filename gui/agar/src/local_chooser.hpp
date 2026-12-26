#pragma once

#include "ui.hpp"
#include "widgets/kdx_list.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class App;

// A window in the skin that lists a folder of this computer, folders first
// and without hidden files, to choose a file to upload. It starts in $HOME,
// then in the folder last shown. A double click or Return opens a folder or
// chooses a file.
struct LocalChooser {
	using Choose = std::function<void(const std::string &file)>;

	explicit LocalChooser(App &app);

	// destination is the remote folder's name, for the title.
	void open(const std::string &destination, Choose choose);
	void parent();
	void activate();
	void cancel();

	struct Entry {
		std::string name;
		bool isDir;
		std::uint64_t size;
		std::int64_t modified;
	};

	App &app;
	AG_Window *window;
	AG_Label *where;
	KdxList *list;
	std::string folder; // shown
	std::vector<Entry> entries;

private:
	int folderIcon_, fileIcon_;
	Choose choose_;

	// False, after a message, if the folder cannot be read.
	bool show(const std::string &dir);
};
