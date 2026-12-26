#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace kdx {

struct DirEntry {
	std::string name;
	bool isDir = false;
	std::uint64_t size = 0;
	std::int64_t modified = 0; // Unix time
};

struct User {
	std::uint32_t id = 0;
	std::string name;
};

struct NewsGroup {
	std::string name;
	std::uint32_t messages = 0;
	std::string description;
};

struct NewsMessage {
	std::uint32_t id = 0;
	std::string title;
	std::string from;
};

struct Connected {
	std::string server;
};

struct Disconnected {
	std::string reason;
};

struct ChatLine {
	std::string from; // empty for server notices
	std::string text;
};

struct DirListing {
	std::string path;
	std::vector<DirEntry> entries;
	std::string error; // non-empty when the request failed
};

struct UserListChanged {
	std::vector<User> users;
};

struct TransferProgress {
	std::uint32_t id = 0;
	std::string name;
	std::uint64_t done = 0;
	std::uint64_t total = 0;
};

struct NewsGroupList {
	std::vector<NewsGroup> groups;
};

struct NewsMessageList {
	std::string group;
	std::vector<NewsMessage> messages;
};

struct NewsBody {
	std::string group;
	std::uint32_t id = 0;
	std::string text;
};

using Event = std::variant<Connected, Disconnected, ChatLine, DirListing, UserListChanged,
                           TransferProgress, NewsGroupList, NewsMessageList, NewsBody>;

} // namespace kdx
