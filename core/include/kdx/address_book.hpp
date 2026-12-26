#pragma once

#include <kdx/client.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace kdx {

// A server or a tracker somebody wants to find again.
struct Bookmark {
	std::string name;
	std::string address; // as typed: host, host:port or [v6 address]:port
	std::string login;   // empty for a guest
	std::string password;
	std::uint32_t connects = 0;   // times a login there succeeded
	std::int64_t lastConnect = 0; // Unix time of the last one, 0 for never
	bool tracker = false;         // a tracker: no login, and another usual port
};

// What connect() needs for a bookmark. name is the name to show to other
// users and is not the bookmark's. False if the address cannot be read.
bool connectOptions(const Bookmark &bookmark, const std::string &name, ConnectOptions &options);

// The bookmarks of one user, kept in a text file. Passwords are stored as
// they are, so the file is made readable by its owner only.
class AddressBook {
public:
	// A file that does not exist yet is an empty book and no error. After a
	// failure the book has no file, so that save() cannot replace what could
	// not be read.
	bool load(const std::string &file, std::string &error);
	// Writes the file that was loaded, replacing it in one step. Folders on
	// the way are created.
	bool save(std::string &error) const;

	const std::string &file() const { return file_; }
	const std::vector<Bookmark> &items() const { return items_; }
	std::vector<Bookmark> &items() { return items_; }

	// Counts a successful login at items()[index].
	void connected(std::size_t index, std::int64_t now);

private:
	std::string file_;
	std::vector<Bookmark> items_;
};

// Where a user's address book is kept unless they say otherwise: under
// ~/Library/Application Support on a Mac, under $XDG_CONFIG_HOME or ~/.config
// elsewhere. Empty if there is no home directory to put it in.
std::string defaultAddressBookFile();

} // namespace kdx
