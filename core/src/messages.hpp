#pragma once

#include "bytes.hpp"
#include "cipher.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Payloads of the session and chat messages. Every integer is big-endian.
// Parsers return nothing for a payload that does not hold what it declares.

namespace kdx {
namespace proto {

namespace op {
constexpr std::uint32_t kError = 1;
constexpr std::uint32_t kSetIdentity = 100;
constexpr std::uint32_t kUserList = 101;
constexpr std::uint32_t kUserChanged = 102;
constexpr std::uint32_t kUserJoined = 103;
constexpr std::uint32_t kUserDeparted = 104;
constexpr std::uint32_t kServerInfo = 105;
constexpr std::uint32_t kServerGreeting = 107;
constexpr std::uint32_t kPing = 108;
constexpr std::uint32_t kPong = 109;
constexpr std::uint32_t kJoinChat = 202;
constexpr std::uint32_t kChatWindowInfo = 203;
constexpr std::uint32_t kLeaveChat = 204;
constexpr std::uint32_t kChatUserJoined = 205;
constexpr std::uint32_t kChatUserDeparted = 206;
constexpr std::uint32_t kSendChatText = 207;
constexpr std::uint32_t kRecvChatText = 208;
constexpr std::uint32_t kSendPrivateMessage = 300;
constexpr std::uint32_t kPrivateMessageIn = 301;
} // namespace op

constexpr std::uint32_t kPublicChat = 1;
constexpr std::uint32_t kDefaultDccPort = 10600;
constexpr std::size_t kPrivateMessageMax = 0x4000;

using Rgb = std::array<std::uint8_t, 3>;
constexpr Rgb kDefaultForeground = {0x00, 0x00, 0x00};
constexpr Rgb kDefaultBackground = {0xff, 0xcc, 0x00};

// A 32x32 picture as it travels: version, palette size - 1, the palette,
// then 4 or 8 bits a pixel. This one is ours, not the vendor's.
const Bytes &defaultIconBlock();

// The pixels of an icon block, 0xRRGGBB, row by row; empty if it cannot be read.
std::vector<std::uint32_t> decodeIcon(View block);

struct UserRecord {
	std::uint32_t id = 0;
	std::uint32_t dccPort = 0;
	Rgb foreground = kDefaultForeground;
	Rgb background = kDefaultBackground;
	std::string name;
	std::string status;
	std::string extra;
	Bytes icon; // the icon block as received, possibly empty
};

struct Identity {
	std::string name;
	Rgb foreground = kDefaultForeground;
	Rgb background = kDefaultBackground;
	Bytes icon;                              // empty: defaultIconBlock()
	std::uint32_t dccPort = kDefaultDccPort;
};

// 100. The name is cut at 255 bytes.
Bytes buildSetIdentity(const Identity &identity);

// One record at off and the distance to the next one.
std::optional<std::pair<UserRecord, std::size_t>> parseUserRecord(View payload, std::size_t off);

struct UserList {
	std::vector<UserRecord> users;
	bool clean = true; // false if the records did not end where the payload does
};

// 101. Also reads 102 and 103, which hold one record.
UserList parseUserList(View payload);

// 104: the id of the user who left.
std::optional<std::uint32_t> parseUserDeparted(View payload);

struct ServerInfo {
	MasterKey transferKey{};
	std::uint16_t transferPort = 0; // 0: transfers use the port of the login
	std::uint32_t userId = 0;       // our own id on this connection
	std::uint16_t version = 0;
	std::string name;
	std::string description;
	std::string hostname;
};

// 105.
std::optional<ServerInfo> parseServerInfo(View payload);

// 107: the text after four bytes.
std::optional<std::string> parseGreeting(View payload);

// 202 and 204.
Bytes buildJoinChat(std::uint32_t chatId);
Bytes buildLeaveChat(std::uint32_t chatId);

struct ChatWindowInfo {
	std::uint64_t timestamp = 0;
	std::uint32_t chatId = 0;
	std::uint16_t flags = 0;
	std::vector<std::uint32_t> members;
	std::string name;
};

// 203.
std::optional<ChatWindowInfo> parseChatWindowInfo(View payload);

struct ChatUser {
	std::uint32_t chatId = 0;
	std::uint32_t userId = 0;
};

// 205 and 206.
std::optional<ChatUser> parseChatUser(View payload);

// 207.
Bytes buildChatText(std::uint32_t chatId, std::string_view text);

struct ChatText {
	std::uint32_t chatId = 0;
	std::uint32_t senderId = 0;
	std::uint32_t flags = 0;
	std::string text;
};

// 208.
std::optional<ChatText> parseChatText(View payload);

// 300. The text is cut at kPrivateMessageMax bytes.
Bytes buildPrivateMessage(std::uint32_t userId, std::string_view text);

struct PrivateMessage {
	std::uint32_t from = 0;
	std::string text;
};

// 301.
std::optional<PrivateMessage> parsePrivateMessage(View payload);

// Type 1 answers every request: 0/0 means done, anything else is a refusal.
struct ErrorReply {
	std::uint16_t major = 0;
	std::uint16_t minor = 0;
	std::uint32_t opcode = 0; // the request it answers

	bool ok() const { return major == 0 && minor == 0; }
	// The vendor's wording where it is known, else "error major/minor".
	std::string message() const;
};

std::optional<ErrorReply> parseError(View payload);

} // namespace proto
} // namespace kdx
