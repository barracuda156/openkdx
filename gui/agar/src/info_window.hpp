#pragma once

#include "ui.hpp"

#include <kdx/events.hpp>

class App;

// "KDX File Info": what the server says about a file or folder. The name can
// be edited; Save renames the item if it changed.
struct InfoWindow {
	explicit InfoWindow(App &app);

	// The answer to kdx::Client::getInfo(), or a message if it failed.
	void apply(const kdx::FileInfo &info);
	void save();
	void cancel();

	App &app;
	AG_Window *window;
	AG_Textbox *name;
	AG_Label *kind;
	AG_Label *size;
	AG_Label *created;
	AG_Label *modified;
	AG_Label *where;

private:
	kdx::FileInfo shown_;
	bool opened_ = false;
};
