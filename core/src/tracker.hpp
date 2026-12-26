#pragma once

#include "bytes.hpp"

#include <string>
#include <string_view>
#include <vector>

// Payloads of the messages a tracker, the directory of servers, understands.

namespace kdx {
namespace proto {

namespace op {
constexpr std::uint32_t kGetTrackerGroups = 700;
constexpr std::uint32_t kTrackerGroups = 701;
constexpr std::uint32_t kGetTrackerServers = 702;
constexpr std::uint32_t kTrackerServers = 703;
} // namespace op

constexpr std::size_t kTrackerNameMax = 255;

struct TrackerGroupRecord {
	std::uint16_t servers = 0;
	std::string name;
	std::string description;
};

struct TrackerServerRecord {
	std::uint64_t registered = 0; // KDX time since when the tracker lists it
	std::uint16_t users = 0;
	std::uint32_t address = 0; // IPv4
	std::uint16_t port = 0;
	std::string name;
	std::string description;
};

template <class Record> struct TrackerList {
	std::uint32_t declared = 0; // what the tracker said, never trusted
	std::vector<Record> items;
	bool clean = true; // false if the records did not end where the payload does
};

// 702. The name is cut to kTrackerNameMax bytes.
Bytes buildGetTrackerServers(std::string_view group);

// 701.
TrackerList<TrackerGroupRecord> parseTrackerGroups(View payload);
// 703. A tracker answers for an empty group with no payload at all.
TrackerList<TrackerServerRecord> parseTrackerServers(View payload);

} // namespace proto
} // namespace kdx
