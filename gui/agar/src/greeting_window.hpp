#pragma once

#include "ui.hpp"
#include "widgets/kdx_text_pane.hpp"

#include <string>

// The server's welcome text, titled with the connection's name.
struct GreetingWindow {
	GreetingWindow();

	// Leaves the keyboard focus where it is.
	void show(const std::string &connection, const std::string &text);
	// Empty and hidden.
	void clear();
	bool hasText() const { return hasText_; }

	AG_Window *window;
	KdxTextPane *text;

private:
	bool hasText_ = false;
};
