#pragma once

#include "ui.hpp"
#include "widgets/kdx_list.hpp"
#include "widgets/kdx_text_input.hpp"

#include <kdx/client.hpp>

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

class App;

// Private conversations, one per user of the current connection. They stay
// readable after the connection ends and are dropped when the next one logs in,
// because user ids belong to a connection.
struct MessagesWindow {
	MessagesWindow(App &app, kdx::Client &client);

	// Shows the selected conversation, which counts as read, with the cursor in
	// the input.
	void show();
	// The conversation with user, made if needed, with the cursor in the input.
	void open(const kdx::User &user);
	// Neither opens the window nor takes the focus.
	void apply(const kdx::PrivateMessage &message);
	void reset();

	App &app;
	kdx::Client &client;
	AG_Window *window;
	KdxList *list;
	AG_Textbox *log;
	KdxTextInput *input;

private:
	struct Conversation {
		std::uint32_t userId;
		std::string name;
		std::deque<std::string> lines;
		int unread = 0;
	};

	int conversationWith(std::uint32_t userId, const std::string &name);
	void select(int index);
	void selectedByUser();
	void send();
	void addLine(int index, const std::string &line);
	void showLog();
	void fillList();

	std::vector<Conversation> conversations_;
	int current_ = -1;
};
