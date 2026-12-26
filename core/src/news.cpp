#include "news.hpp"

#include <utility>

namespace kdx {
namespace proto {
namespace {

constexpr std::size_t kGroupHead = 0x18;
constexpr std::size_t kMessagesHead = 0x10;
constexpr std::size_t kMessageHead = 0x20;
constexpr std::size_t kPostHead = 0x10;
constexpr std::size_t kNoticeLen = 12;

std::optional<std::pair<Newsgroup, std::size_t>> parseGroupRecord(View payload, std::size_t off)
{
	const std::optional<View> head = payload.sub(off, kGroupHead);
	if (!head)
		return std::nullopt;
	const std::uint8_t *p = head->data();
	const std::size_t nameLen = p[0x16];
	const std::size_t descriptionLen = p[0x17];
	const std::size_t declared = kGroupHead + nameLen + descriptionLen;
	if (!payload.has(off, declared))
		return std::nullopt;

	Newsgroup g;
	g.timestamp = loadBe64(p);
	g.id = loadBe32(p + 0x08);
	g.messages = loadBe16(p + 0x10);
	g.name = wireText(p + kGroupHead, nameLen);
	g.description = wireText(p + kGroupHead + nameLen, descriptionLen);
	return std::make_pair(std::move(g), round4(declared));
}

std::optional<std::pair<NewsMessage, std::size_t>> parseMessageRecord(View payload,
                                                                      std::size_t off)
{
	const std::optional<View> head = payload.sub(off, kMessageHead);
	if (!head)
		return std::nullopt;
	const std::uint8_t *p = head->data();
	const std::size_t bodyLen = loadBe16(p + 0x18);
	const std::size_t fromLen = p[0x1c];
	const std::size_t loginLen = p[0x1d];
	const std::size_t titleLen = p[0x1e];
	const std::size_t declared = kMessageHead + fromLen + loginLen + titleLen + bodyLen;
	if (!payload.has(off, declared))
		return std::nullopt;

	NewsMessage m;
	m.timestamp = loadBe64(p);
	m.groupId = loadBe32(p + 0x08);
	m.id = loadBe32(p + 0x0c);
	const std::uint8_t *s = p + kMessageHead;
	m.from = wireText(s, fromLen);
	s += fromLen;
	m.login = wireText(s, loginLen);
	s += loginLen;
	m.title = wireText(s, titleLen);
	s += titleLen;
	m.body = wireText(s, bodyLen);
	return std::make_pair(std::move(m), round4(declared));
}

Bytes twoIds(std::uint32_t a, std::uint32_t b)
{
	Writer w;
	w.u32(a);
	w.u32(b);
	return w.take();
}

} // namespace

NewsgroupList parseNewsgroupList(View payload)
{
	NewsgroupList list;
	const std::optional<std::uint32_t> declared = payload.u32(0);
	if (!declared) {
		list.clean = false;
		return list;
	}
	const std::uint32_t count = *declared;
	std::size_t off = 4;
	bool broken = false;
	for (std::uint32_t i = 0; i < count && payload.has(off, kGroupHead); i++) {
		auto record = parseGroupRecord(payload, off);
		if (!record) {
			broken = true;
			break;
		}
		list.groups.push_back(std::move(record->first));
		off += record->second;
	}
	if (broken || off != payload.size() ||
	    static_cast<std::uint64_t>(list.groups.size()) != count)
		list.clean = false;
	return list;
}

Bytes buildGetNewsMessages(std::uint32_t groupId)
{
	Writer w;
	w.u32(groupId);
	return w.take();
}

NewsMessages parseNewsMessages(View payload)
{
	NewsMessages list;
	if (!payload.has(0, kMessagesHead)) {
		list.clean = false;
		return list;
	}
	list.groupId = loadBe32(payload.data());
	const std::uint32_t count = loadBe32(payload.data() + 0x0c);
	std::size_t off = kMessagesHead;
	bool broken = false;
	for (std::uint32_t i = 0; i < count && payload.has(off, kMessageHead); i++) {
		auto record = parseMessageRecord(payload, off);
		if (!record) {
			broken = true;
			break;
		}
		list.messages.push_back(std::move(record->first));
		off += record->second;
	}
	if (broken || off != payload.size() ||
	    static_cast<std::uint64_t>(list.messages.size()) != count)
		list.clean = false;
	return list;
}

Bytes buildGetNewsMessage(std::uint32_t groupId, std::uint32_t messageId)
{
	return twoIds(groupId, messageId);
}

std::optional<NewsMessage> parseNewsMessage(View payload)
{
	auto record = parseMessageRecord(payload, 0);
	if (!record || payload.size() > record->second)
		return std::nullopt;
	return std::move(record->first);
}

Bytes buildPostNews(std::uint32_t groupId, std::string_view title, std::string_view body)
{
	title = title.substr(0, kNewsTitleMax);
	body = body.substr(0, kNewsBodyMax);
	Writer w(kPostHead);
	w.setU32(0x00, groupId);
	w.setU16(0x0c, static_cast<std::uint16_t>(body.size()));
	w.setU8(0x0e, static_cast<std::uint8_t>(title.size()));
	w.str(title);
	w.str(body);
	return w.take();
}

Bytes buildDeleteNewsMessage(std::uint32_t groupId, std::uint32_t messageId)
{
	return twoIds(groupId, messageId);
}

std::optional<NewsNotice> parseNewsNotice(View payload)
{
	if (payload.size() != kNoticeLen)
		return std::nullopt;
	const std::uint8_t *p = payload.data();
	NewsNotice n;
	n.groupId = loadBe32(p);
	n.messageId = loadBe32(p + 4);
	n.count = loadBe32(p + 8);
	return n;
}

} // namespace proto
} // namespace kdx
