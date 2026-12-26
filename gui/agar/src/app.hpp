#pragma once

#include "agar.hpp"
#include "options.hpp"

class App {
public:
	explicit App(const Options &options);
	App(const App &) = delete;
	App &operator=(const App &) = delete;

	const Options &options() const { return options_; }

private:
	Options options_;
	AG_Window *window_ = nullptr;
};
