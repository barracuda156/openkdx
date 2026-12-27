#pragma once

#include "bytes.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The chat and user messages as a server reads and writes them. Parsers
// return nothing for a payload that does not hold what it declares. Text the
// server only passes on is kept as the bytes that came in.

namespace kdx {
namespace srv {
namespace chat {

namespace op {
constexpr std::uint32_t kDisconnectUser = 150;
constexpr std::uint32_t kDisconnectMessage = 151;
constexpr std::uint32_t kGetUserInfo = 152;
constexpr std::uint32_t kUserInfo = 153;
constexpr std::uint32_t kSendBroadcast = 154;
constexpr std::uint32_t kBroadcast = 155;
constexpr std::uint32_t kCreatePrivateChat = 200;
constexpr std::uint32_t kDeleteChat = 201;
constexpr std::uint32_t kJoinChat = 202;
constexpr std::uint32_t kChatWindowInfo = 203;
constexpr std::uint32_t kLeaveChat = 204;
constexpr std::uint32_t kChatUserJoined = 205;
constexpr std::uint32_t kChatUserDeparted = 206;
constexpr std::uint32_t kSendChatText = 207;
constexpr std::uint32_t kChatText = 208;
constexpr std::uint32_t kSetChatTopic = 209;
constexpr std::uint32_t kChatTopicChanged = 210;
constexpr std::uint32_t kChatInvite = 211;
constexpr std::uint32_t kChatInvitation = 212;
constexpr std::uint32_t kGetChatList = 214;
constexpr std::uint32_t kChatList = 215;
constexpr std::uint32_t kPrivateChat = 216;
constexpr std::uint32_t kCreateChat = 217;
constexpr std::uint32_t kGetChat = 218;
constexpr std::uint32_t kChatInfo = 219;
constexpr std::uint32_t kSetChat = 220;
constexpr std::uint32_t kChatDeleted = 221;
constexpr std::uint32_t kSendPrivateMessage = 300;
constexpr std::uint32_t kPrivateMessage = 301;
} // namespace op

// Names, descriptions and topics have a u8 length on the wire.
constexpr std::size_t kMaxString = 255;
// A chat line and a broadcast. A private message has proto::kPrivateMessageMax.
constexpr std::size_t kMaxText = 0x4000;
// A ban asked for with 150 is clamped to this many seconds, as the vendor's is.
constexpr std::uint32_t kMaxBanSeconds = 0x80000;

// 152, 201, 202, 204 and 218: an id in the first word.
std::optional<std::uint32_t> parseId(View payload);

// 203, and 216 with a time of 0.
Bytes buildWindowInfo(std::uint64_t when, std::uint32_t chatId, std::uint16_t flags,
                      const std::vector<std::uint32_t> &members, std::string_view name);

// 205 and 206.
Bytes buildChatUser(std::uint32_t chatId, std::uint32_t userId);

// 207: the chat a line is for.
std::optional<std::uint32_t> parseChatTextChat(View payload);
// 208 from a 207: the request with the chat and the sender written in and
// the text cut at max bytes. The request has passed parseChatTextChat().
Bytes relayChatText(View request, std::uint32_t chatId, std::uint32_t senderId, std::size_t max);

struct TopicRequest {
	std::uint32_t chatId = 0;
	std::string topic;
};

// 209.
std::optional<TopicRequest> parseSetTopic(View payload);
// 210.
Bytes buildTopicChanged(std::uint64_t when, std::uint32_t chatId, std::uint32_t userId,
                        std::string_view topic, std::string_view nickname);

struct InviteRequest {
	std::uint32_t chatId = 0;
	std::vector<std::uint32_t> users; // as many as the payload holds of those declared
};

// 211.
std::optional<InviteRequest> parseInvite(View payload);
// 212. count: how many this request asked in.
Bytes buildInvitation(std::uint32_t chatId, std::uint32_t inviterId, std::uint32_t count,
                      std::string_view name);

struct ListEntry {
	std::uint32_t chatId = 0;
	std::uint16_t flags = 0;
	std::uint16_t members = 0;
	std::string_view name;
	std::string_view description;
};

// 215.
Bytes buildChatList(const std::vector<ListEntry> &chats);

struct Record {
	std::uint32_t chatId = 0;
	std::uint32_t joinMask = 0;
	std::uint32_t sendMask = 0;
	std::uint32_t topicMask = 0;
	std::uint16_t flags = 0;
	std::string name;
	std::string description;
};

// 217 and 220.
std::optional<Record> parseRecord(View payload);
// 219.
Bytes buildRecord(const Record &record);

// 221.
Bytes buildDeleted(std::uint32_t chatId);

struct Disconnect {
	std::uint32_t userId = 0;
	std::uint32_t banSeconds = 0; // clamped to kMaxBanSeconds
	bool quiet = false;           // the target is not told why
	std::string message;
};

// 150.
std::optional<Disconnect> parseDisconnect(View payload);
// 151.
Bytes buildDisconnectMessage(std::string_view message, std::string_view by);

struct UserInfo {
	std::uint32_t userId = 0;
	std::uint64_t connected = 0; // KDX time
	std::uint64_t lastActive = 0;
	std::string address; // host:port
	std::string nickname;
	std::string realName;
	std::string login;
	std::string className;
};

// 153.
Bytes buildUserInfo(const UserInfo &info);

// 154: the text.
std::optional<View> parseBroadcast(View payload);
// 155.
Bytes buildBroadcast(std::uint32_t senderId, View text);

// 300: the user a message is for.
std::optional<std::uint32_t> parsePrivateMessageTarget(View payload);
// 301 from a 300: the request with the sender written over the target and
// the text cut at max bytes. The request has passed
// parsePrivateMessageTarget().
Bytes relayPrivateMessage(View request, std::uint32_t senderId, std::size_t max);

} // namespace chat
} // namespace srv
} // namespace kdx
