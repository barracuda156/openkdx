#pragma once

#include "bytes.hpp"
#include "news.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The news messages as a server reads and writes them. 605 to 614 are named
// in proto::op; the group requests are named here.

namespace kdx {
namespace srv {
namespace news {

namespace op {
constexpr std::uint32_t kCreateNewsgroup = 600;
constexpr std::uint32_t kDeleteNewsgroup = 601;
constexpr std::uint32_t kGetNewsgroup = 602;
constexpr std::uint32_t kNewsgroupInfo = 603;
constexpr std::uint32_t kSetNewsgroup = 604;
} // namespace op

// The word at +0x04 of a 608: 7 as a rule, 1 in the empty list the original
// server sends for a group the asker may not read.
constexpr std::uint32_t kMessagesWord = 7;
constexpr std::uint32_t kHiddenMessagesWord = 1;

// The record 600 and 604 carry and 603 answers with.
struct GroupInfo {
	std::uint32_t id = 0;     // 0 in a 600
	std::uint64_t newest = 0; // KDX time of the newest post, 0 without one
	std::uint32_t readMask = 0; // bit 31 is account class 0
	std::uint32_t postMask = 0;
	std::array<std::uint8_t, 8> extra{}; // meaning unknown; kept as given
	std::uint16_t count = 0;             // messages in the group
	std::uint16_t archiveKb = 0;
	std::string name;
	std::string description;
};

// 600 and 604. Bytes after the strings are ignored.
std::optional<GroupInfo> parseGroupInfo(View payload);
// 603.
Bytes buildGroupInfo(const GroupInfo &info);

// 601, 602 and 607 name a group, 609 and 612 a message in one.
std::optional<std::uint32_t> parseGroupId(View payload);

struct MessageRef {
	std::uint32_t group = 0;
	std::uint32_t message = 0;
};

std::optional<MessageRef> parseMessageRef(View payload);

// 606.
Bytes buildGroupList(const std::vector<proto::Newsgroup> &groups);

// 608 and 610. Every record names group, whatever the messages hold.
Bytes buildMessages(std::uint32_t group, const std::vector<proto::NewsMessage> &messages,
                    std::uint32_t word = kMessagesWord);
Bytes buildMessage(std::uint32_t group, const proto::NewsMessage &message);
// The bytes a message takes in a 608, which a group's archive size counts.
std::size_t recordSize(const proto::NewsMessage &message);

// 611.
struct Post {
	std::uint32_t group = 0;
	std::string title;
	std::string body;
	std::size_t titleBytes = 0; // as sent, before any conversion to UTF-8
	std::size_t bodyBytes = 0;
};

std::optional<Post> parsePost(View payload);

// 613 and 614.
Bytes buildNotice(std::uint32_t group, std::uint32_t message, std::uint32_t count);

} // namespace news
} // namespace srv
} // namespace kdx
