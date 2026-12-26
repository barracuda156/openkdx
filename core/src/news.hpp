#pragma once

#include "bytes.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Payloads of the news messages.

namespace kdx {
namespace proto {

namespace op {
constexpr std::uint32_t kGetNewsgroupList = 605;
constexpr std::uint32_t kNewsgroupList = 606;
constexpr std::uint32_t kGetNewsMessages = 607;
constexpr std::uint32_t kNewsMessages = 608;
constexpr std::uint32_t kGetNewsMessage = 609;
constexpr std::uint32_t kNewsMessage = 610;
constexpr std::uint32_t kPostNewsMessage = 611;
constexpr std::uint32_t kDeleteNewsMessage = 612;
constexpr std::uint32_t kNewsMessagePosted = 613;
constexpr std::uint32_t kNewsMessageDeleted = 614;
} // namespace op

constexpr std::size_t kNewsTitleMax = 0x80;
constexpr std::size_t kNewsBodyMax = 0x4000;

struct Newsgroup {
	std::uint32_t id = 0;
	std::uint64_t timestamp = 0; // KDX time of the newest post, 0 without one
	std::uint16_t messages = 0;
	std::string name;
	std::string description;
};

struct NewsgroupList {
	std::vector<Newsgroup> groups;
	bool clean = true; // false if the records did not end where the payload does
};

// 606.
NewsgroupList parseNewsgroupList(View payload);

struct NewsMessage {
	std::uint32_t id = 0;
	std::uint32_t groupId = 0;
	std::uint64_t timestamp = 0; // KDX time
	std::string from;            // the poster's display name
	std::string login;
	std::string title;
	std::string body;
};

struct NewsMessages {
	std::uint32_t groupId = 0;
	std::vector<NewsMessage> messages; // oldest first
	bool clean = true;
};

// 607 and 608.
Bytes buildGetNewsMessages(std::uint32_t groupId);
NewsMessages parseNewsMessages(View payload);

// 609 and 610. A 610 is one record and nothing after it.
Bytes buildGetNewsMessage(std::uint32_t groupId, std::uint32_t messageId);
std::optional<NewsMessage> parseNewsMessage(View payload);

// 611. Title and body are cut at kNewsTitleMax and kNewsBodyMax bytes.
Bytes buildPostNews(std::uint32_t groupId, std::string_view title, std::string_view body);

// 612.
Bytes buildDeleteNewsMessage(std::uint32_t groupId, std::uint32_t messageId);

struct NewsNotice {
	std::uint32_t groupId = 0;
	std::uint32_t messageId = 0;
	std::uint32_t count = 0; // messages in the group after the change
};

// 613 and 614: exactly twelve bytes.
std::optional<NewsNotice> parseNewsNotice(View payload);

} // namespace proto
} // namespace kdx
