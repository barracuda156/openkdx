#pragma once

#include <string>

struct Options {
	std::string driver;
	std::string assets;
	std::string shot;
	int afterMs = 1500;
};
