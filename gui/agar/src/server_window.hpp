#pragma once

#include "ui.hpp"

#include <kdx/address_book.hpp>

#include <functional>

// The Connect window and the Bookmark window: a name, an address, a login and a
// password over Cancel and Connect or Save. Return in a field presses the
// second button, Escape presses Cancel. The fields keep their text when the
// window closes.
struct ServerWindow {
	enum Kind { Connect, Bookmark };
	// Gets what was typed; false keeps the window open.
	using Submit = std::function<bool(const kdx::Bookmark &)>;

	ServerWindow(Kind kind, Submit submit);

	// Shows the window with the focus in the address (Connect) or the name.
	void open();
	void open(const kdx::Bookmark &values);
	void fill(const kdx::Bookmark &values);
	// The name and the address without spaces around them.
	kdx::Bookmark values() const;
	void submit();
	void cancel();

	AG_Window *window;
	AG_Textbox *name;
	AG_Textbox *address;
	AG_Textbox *login;
	AG_Textbox *password;

private:
	AG_Textbox *first_;
	Submit submit_;
};
