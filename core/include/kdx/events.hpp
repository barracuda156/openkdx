#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace kdx {

// Folder and file names from the root down; empty is the root. A name may
// hold any character, a slash included.
using Path = std::vector<std::string>;

struct DirEntry {
	std::string name;
	bool isDir = false;
	std::uint64_t size = 0;
	std::int64_t modified = 0; // Unix time, 0 if unknown
	std::string type;          // the server's type tag, often empty
	bool isAlias = false;      // stands for an item elsewhere on the server
};

struct User {
	std::uint32_t id = 0;
	std::string name;
	std::uint32_t foreground = 0x000000; // 0xRRGGBB
	std::uint32_t background = 0xffcc00;
	// kUserIconSide rows of as many 0xRRGGBB pixels, or empty without an icon.
	std::vector<std::uint32_t> icon{};
};

constexpr int kUserIconSide = 32;

struct NewsGroup {
	std::uint32_t id = 0;
	std::string name;
	std::uint32_t messages = 0;
	std::string description;
};

struct NewsMessage {
	std::uint32_t id = 0;
	std::string title;
	std::string from;
	std::int64_t posted = 0; // Unix time, 0 if unknown
};

// The login was accepted.
struct Connected {
	std::string server; // the address that was asked for
};

// What the server says about itself, soon after Connected.
struct ServerInfo {
	std::string name;
	std::string description;
	std::string hostname;
	std::uint32_t userId = 0; // our own
};

// The connection is gone or was never made. reason is empty when
// disconnect() was called.
struct Disconnected {
	std::string reason;
};

// The server's welcome text, once after the login.
struct Greeting {
	std::string text;
};

struct ChatLine {
	std::string from; // empty for server notices
	std::string text;
	std::uint32_t userId = 0;
};

struct PrivateMessage {
	std::uint32_t userId = 0;
	std::string from;
	std::string text;
};

struct DirListing {
	Path path;
	std::vector<DirEntry> entries;
	std::string error; // non-empty when the request failed
};

// The answer to getInfo().
struct FileInfo {
	Path path;
	DirEntry entry;
	std::int64_t created = 0; // Unix time, 0 if unknown
	std::string error;        // non-empty when the request failed
};

struct UserListChanged {
	std::vector<User> users;
};

enum class TransferState { Active, Done, Failed, Cancelled };

struct TransferProgress {
	std::uint32_t id = 0;
	std::string name;
	std::uint64_t done = 0;
	std::uint64_t total = 0;
	bool upload = false;
	TransferState state = TransferState::Active;
	bool waiting = false; // for its turn, or for the login
	std::string error;    // set when state is Failed
};

struct NewsGroupList {
	std::vector<NewsGroup> groups;
};

struct NewsMessageList {
	std::uint32_t groupId = 0;
	std::vector<NewsMessage> messages; // oldest first
};

struct NewsBody {
	std::uint32_t groupId = 0;
	std::uint32_t id = 0;
	std::string text;
};

// Somebody posted to a group or deleted from it.
struct NewsChanged {
	std::uint32_t groupId = 0;
	std::uint32_t messages = 0;
};

// A tracker is a directory of servers, sorted into groups.
struct TrackerGroup {
	std::string name;
	std::string description;
	std::uint32_t servers = 0;
};

struct TrackerServer {
	std::string name;
	std::string description;
	std::string host; // an IPv4 address in dotted form
	std::uint16_t port = 0;
	std::uint32_t users = 0;
	std::int64_t online = 0; // Unix time since when the tracker lists it, 0 if unknown
};

// The answer to listTrackerGroups().
struct TrackerGroupList {
	std::vector<TrackerGroup> groups;
	std::string error; // non-empty when the request failed
};

// The answer to listTrackerServers().
struct TrackerServerList {
	std::string group;
	std::vector<TrackerServer> servers;
	std::string error; // non-empty when the request failed
};

// The server refused a command that has no event of its own to say so.
struct Failure {
	std::string action;
	std::string reason;
};

using Event = std::variant<Connected, Disconnected, ChatLine, DirListing, UserListChanged,
                           TransferProgress, NewsGroupList, NewsMessageList, NewsBody,
                           ServerInfo, PrivateMessage, NewsChanged, Failure, Greeting,
                           FileInfo, TrackerGroupList, TrackerServerList>;

} // namespace kdx
