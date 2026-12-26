#pragma once

#include "ui.hpp"
#include "widgets/kdx_status_line.hpp"

class App;

struct Toolbar {
	explicit Toolbar(App &app);

	// "connecting..." in place of the numbers while a connection is made.
	void showStatus(bool connecting, int connections, int transfers);
	// The Messages button shows how many private messages are unread.
	void setUnread(int count);

	AG_Window *window;
	AG_Button *commands;
	AG_Button *messages;
	KdxStatusLine *status;
};
