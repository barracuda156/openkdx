#include "server/news_wire.hpp"

#include <algorithm>
#include <string_view>

namespace kdx {
namespace srv {
namespace news {
namespace {

constexpr std::size_t kInfoHead = 0x40;
constexpr std::size_t kListHead = 0x18;
constexpr std::size_t kMessagesHead = 0x10;
constexpr std::size_t kRecordHead = 0x20;
constexpr std::size_t kPostHead = 0x10;
constexpr std::size_t kByteLenMax = 0xff;
constexpr std::size_t kBodyLenMax = 0xffff;

// At most max bytes, without splitting a character.
std::string_view cut(std::string_view text, std::size_t max)
{
	if (text.size() <= max)
		return text;
	std::size_t n = max;
	while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xc0) == 0x80)
		n--;
	return text.substr(0, n);
}

void pad4(Writer &w, std::size_t start)
{
	const std::size_t length = w.size() - start;
	w.zeros(round4(length) - length);
}

void appendRecord(Writer &w, std::uint32_t group, const proto::NewsMessage &m)
{
	const std::string_view from = cut(m.from, kByteLenMax);
	const std::string_view login = cut(m.login, kByteLenMax);
	const std::string_view title = cut(m.title, kByteLenMax);
	const std::string_view body = cut(m.body, kBodyLenMax);
	const std::size_t start = w.size();
	w.zeros(kRecordHead);
	w.setU64(start, m.timestamp);
	w.setU32(start + 0x08, group);
	w.setU32(start + 0x0c, m.id);
	w.setU16(start + 0x18, static_cast<std::uint16_t>(body.size()));
	w.setU8(start + 0x1c, static_cast<std::uint8_t>(from.size()));
	w.setU8(start + 0x1d, static_cast<std::uint8_t>(login.size()));
	w.setU8(start + 0x1e, static_cast<std::uint8_t>(title.size()));
	w.str(from);
	w.str(login);
	w.str(title);
	w.str(body);
	pad4(w, start);
}

} // namespace

std::optional<GroupInfo> parseGroupInfo(View payload)
{
	const std::optional<View> head = payload.sub(0, kInfoHead);
	if (!head)
		return std::nullopt;
	const std::uint8_t *p = head->data();
	const std::size_t nameLen = p[0x3c];
	const std::size_t descriptionLen = p[0x3d];
	const std::optional<View> name = payload.sub(kInfoHead, nameLen);
	const std::optional<View> description = payload.sub(kInfoHead + nameLen, descriptionLen);
	if (!name || !description)
		return std::nullopt;

	GroupInfo g;
	g.id = loadBe32(p);
	g.newest = loadBe64(p + 0x10);
	g.readMask = loadBe32(p + 0x18);
	g.postMask = loadBe32(p + 0x1c);
	std::copy(p + 0x20, p + 0x28, g.extra.begin());
	g.count = loadBe16(p + 0x30);
	g.archiveKb = loadBe16(p + 0x32);
	g.name = wireText(*name);
	g.description = wireText(*description);
	return g;
}

Bytes buildGroupInfo(const GroupInfo &info)
{
	const std::string_view name = cut(info.name, kByteLenMax);
	const std::string_view description = cut(info.description, kByteLenMax);
	Writer w(kInfoHead);
	w.setU32(0x00, info.id);
	w.setU64(0x10, info.newest);
	w.setU32(0x18, info.readMask);
	w.setU32(0x1c, info.postMask);
	w.setRaw(0x20, info.extra.data(), info.extra.size());
	w.setU16(0x30, info.count);
	w.setU16(0x32, info.archiveKb);
	w.setU8(0x3c, static_cast<std::uint8_t>(name.size()));
	w.setU8(0x3d, static_cast<std::uint8_t>(description.size()));
	w.str(name);
	w.str(description);
	return w.take();
}

std::optional<std::uint32_t> parseGroupId(View payload)
{
	return payload.u32(0);
}

std::optional<MessageRef> parseMessageRef(View payload)
{
	const std::optional<std::uint32_t> group = payload.u32(0);
	const std::optional<std::uint32_t> message = payload.u32(4);
	if (!group || !message)
		return std::nullopt;
	return MessageRef{*group, *message};
}

Bytes buildGroupList(const std::vector<proto::Newsgroup> &groups)
{
	Writer w;
	w.u32(static_cast<std::uint32_t>(groups.size()));
	for (const proto::Newsgroup &g : groups) {
		const std::string_view name = cut(g.name, kByteLenMax);
		const std::string_view description = cut(g.description, kByteLenMax);
		const std::size_t start = w.size();
		w.zeros(kListHead);
		w.setU64(start, g.timestamp);
		w.setU32(start + 0x08, g.id);
		w.setU16(start + 0x10, g.messages);
		w.setU8(start + 0x16, static_cast<std::uint8_t>(name.size()));
		w.setU8(start + 0x17, static_cast<std::uint8_t>(description.size()));
		w.str(name);
		w.str(description);
		pad4(w, start);
	}
	return w.take();
}

Bytes buildMessages(std::uint32_t group, const std::vector<proto::NewsMessage> &messages,
                    std::uint32_t word)
{
	Writer w(kMessagesHead);
	w.setU32(0x00, group);
	w.setU32(0x04, word);
	w.setU32(0x0c, static_cast<std::uint32_t>(messages.size()));
	for (const proto::NewsMessage &m : messages)
		appendRecord(w, group, m);
	return w.take();
}

Bytes buildMessage(std::uint32_t group, const proto::NewsMessage &message)
{
	Writer w;
	appendRecord(w, group, message);
	return w.take();
}

std::size_t recordSize(const proto::NewsMessage &m)
{
	return round4(kRecordHead + cut(m.from, kByteLenMax).size() +
	              cut(m.login, kByteLenMax).size() + cut(m.title, kByteLenMax).size() +
	              cut(m.body, kBodyLenMax).size());
}

std::optional<Post> parsePost(View payload)
{
	const std::optional<View> head = payload.sub(0, kPostHead);
	if (!head)
		return std::nullopt;
	const std::uint8_t *p = head->data();
	const std::size_t bodyLen = loadBe16(p + 0x0c);
	const std::size_t titleLen = p[0x0e];
	const std::optional<View> title = payload.sub(kPostHead, titleLen);
	const std::optional<View> body = payload.sub(kPostHead + titleLen, bodyLen);
	if (!title || !body)
		return std::nullopt;

	Post post;
	post.group = loadBe32(p);
	post.title = wireText(*title);
	post.body = wireText(*body);
	post.titleBytes = titleLen;
	post.bodyBytes = bodyLen;
	return post;
}

Bytes buildNotice(std::uint32_t group, std::uint32_t message, std::uint32_t count)
{
	Writer w;
	w.u32(group);
	w.u32(message);
	w.u32(count);
	return w.take();
}

} // namespace news
} // namespace srv
} // namespace kdx
