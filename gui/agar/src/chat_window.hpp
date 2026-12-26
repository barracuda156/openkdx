#pragma once

#include "ui.hpp"

#include <kdx/client.hpp>

#include <deque>
#include <string>

struct ChatWindow {
	explicit ChatWindow(kdx::Client &client);

	void apply(const kdx::ChatLine &line);
	void addNotice(const std::string &text);
	void send();

	kdx::Client &client;
	AG_Window *window;
	AG_Textbox *log;
	AG_Textbox *input;

private:
	void addLine(const std::string &text);

	std::deque<std::string> lines_;
};
