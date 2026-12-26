#pragma once

#include <kdx/client.hpp>

#include <string>

struct Options {
	std::string driver;
	std::string assets;
	kdx::Path path;
	std::string shot;
	int afterMs = 1500;
	std::string script;
	std::string shotDir = ".";
	std::string scriptAddress; // for the scripts that type an address
	int bench = 0;
	kdx::ConnectOptions server; // no host: nothing to connect to at start
	std::string addressBook;    // empty: kdx::defaultAddressBookFile()
};
