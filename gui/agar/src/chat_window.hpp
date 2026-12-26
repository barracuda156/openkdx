#pragma once

#include "ui.hpp"
#include "user_list.hpp"
#include "widgets/kdx_text_input.hpp"

#include <kdx/client.hpp>

#include <deque>
#include <optional>
#include <string>

// The public chat of the connection: the text, the input under it and the
// users on the right, as the original lays it out.
struct ChatWindow {
	ChatWindow(App &app, kdx::Client &client);

	void apply(const kdx::ChatLine &line);
	void apply(const kdx::UserListChanged &change) { users->apply(change.users); }
	void addNotice(const std::string &text);
	void send();
	// The title names the connection; empty when there is none.
	void setSessionName(const std::string &name);

	kdx::Client &client;
	AG_Window *window;
	AG_Textbox *log;
	KdxTextInput *input;
	std::optional<UserRows> users;

private:
	void addLine(const std::string &text);

	std::deque<std::string> lines_;
};
