#pragma once

#include "ui.hpp"

#include <string>

class App;

struct Toolbar {
	explicit Toolbar(App &app);

	void setStatus(const std::string &text);

	AG_Window *window;
	AG_Label *status;
};
