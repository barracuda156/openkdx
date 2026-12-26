#pragma once

#include "ui.hpp"
#include "widgets/kdx_popup_button.hpp"

#include <kdx/address_book.hpp>

#include <functional>

// The Connect window and the Bookmark window: a type (server or tracker), a
// name, an address, a login and a password over Cancel and Connect or Save.
// Return in a field presses the second button, Escape presses Cancel. The
// fields keep their text when the window closes. A tracker has no login, so
// those two fields are greyed out for one.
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
	void setTracker(bool tracker);

	AG_Window *window;
	KdxPopupButton *type;
	AG_Textbox *name;
	AG_Textbox *address;
	AG_Textbox *login;
	AG_Textbox *password;

private:
	void showTypes();

	AG_Textbox *first_;
	Submit submit_;
	bool tracker_ = false;
};
