#pragma once

#include <string>

struct Options {
	std::string driver;
	std::string assets;
	std::string path = "/";
	std::string shot;
	int afterMs = 1500;
	std::string script;
	std::string shotDir = ".";
	int bench = 0;
};
