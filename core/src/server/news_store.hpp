#pragma once

#include <string>

// The newsgroups of a server and their messages, kept in one file.

namespace kdx {
namespace srv {

class NewsStore {
public:
	// Nothing is read yet.
	explicit NewsStore(const std::string &file);

	// A file that does not exist leaves one empty group, as a fresh server
	// has, and is not an error.
	bool load(std::string &error);

	// Everything above is relied on by other code and stays as it is.
};

} // namespace srv
} // namespace kdx
