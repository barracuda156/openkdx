#include "tracker.hpp"

#include <optional>
#include <utility>

namespace kdx {
namespace proto {
namespace {

constexpr std::size_t kGroupHead = 0x08;
constexpr std::size_t kServerHead = 0x22;

// One record at off and the distance to the next one.
std::optional<std::pair<TrackerGroupRecord, std::size_t>> groupAt(View payload, std::size_t off)
{
	const std::optional<View> head = payload.sub(off, kGroupHead);
	if (!head)
		return std::nullopt;
	const std::uint8_t *p = head->data();
	const std::size_t nameLen = p[0x06], descriptionLen = p[0x07];
	const std::size_t size = kGroupHead + nameLen + descriptionLen;
	if (!payload.has(off, size))
		return std::nullopt;
	TrackerGroupRecord g;
	g.servers = loadBe16(p);
	g.name = wireText(p + kGroupHead, nameLen);
	g.description = wireText(p + kGroupHead + nameLen, descriptionLen);
	return std::make_pair(std::move(g), round4(size));
}

std::optional<std::pair<TrackerServerRecord, std::size_t>> serverAt(View payload, std::size_t off)
{
	const std::optional<View> head = payload.sub(off, kServerHead);
	if (!head)
		return std::nullopt;
	const std::uint8_t *p = head->data();
	const std::size_t nameLen = p[0x19], descriptionLen = p[0x1a];
	const std::size_t size = kServerHead + nameLen + descriptionLen;
	if (!payload.has(off, size))
		return std::nullopt;
	TrackerServerRecord s;
	s.registered = loadBe64(p);
	s.users = loadBe16(p + 0x10);
	s.address = loadBe32(p + 0x1c);
	s.port = loadBe16(p + 0x20);
	s.name = wireText(p + kServerHead, nameLen);
	s.description = wireText(p + kServerHead + nameLen, descriptionLen);
	return std::make_pair(std::move(s), round4(size));
}

template <class Record, class At>
TrackerList<Record> parseList(View payload, std::size_t headSize, At at)
{
	TrackerList<Record> list;
	const std::optional<std::uint32_t> declared = payload.u32(0);
	if (!declared) {
		list.clean = false;
		return list;
	}
	list.declared = *declared;
	std::size_t off = 4;
	bool broken = false;
	while (payload.has(off, headSize)) {
		auto record = at(payload, off);
		if (!record) {
			broken = true;
			break;
		}
		list.items.push_back(std::move(record->first));
		off += record->second;
	}
	if (broken || off != payload.size() ||
	    static_cast<std::uint64_t>(list.items.size()) != list.declared)
		list.clean = false;
	return list;
}

} // namespace

Bytes buildGetTrackerServers(std::string_view group)
{
	if (group.size() > kTrackerNameMax)
		group = group.substr(0, kTrackerNameMax);
	Writer w;
	w.u16(0);
	w.u8(static_cast<std::uint8_t>(group.size()));
	w.u8(0);
	w.str(group);
	return w.take();
}

TrackerList<TrackerGroupRecord> parseTrackerGroups(View payload)
{
	return parseList<TrackerGroupRecord>(payload, kGroupHead, groupAt);
}

TrackerList<TrackerServerRecord> parseTrackerServers(View payload)
{
	if (payload.empty())
		return {};
	return parseList<TrackerServerRecord>(payload, kServerHead, serverAt);
}

} // namespace proto
} // namespace kdx
