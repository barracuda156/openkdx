#include "messages.hpp"

#include <cstring>

namespace kdx {
namespace proto {
namespace {

constexpr std::size_t kUserHead = 0x1c;
constexpr std::size_t kIdentityNameMax = 255;
constexpr std::size_t kIconBlockMax = 0xffff;
constexpr std::size_t kServerInfoHead = 0x4c;
constexpr std::size_t kGreetingHead = 4;
constexpr std::size_t kChatWindowHead = 0x24;
constexpr std::size_t kChatTextHead = 12;
constexpr std::size_t kPrivateHead = 0x10;
constexpr std::size_t kErrorLen = 8;

constexpr int kIconSide = 32;

std::uint8_t iconPixel(int x, int y)
{
	// Doubled offsets from the centre (15.5, 15.5) keep the comparison exact.
	const int dx = 2 * x - 31, dy = 2 * y - 31;
	const int d2 = dx * dx + dy * dy;
	if (d2 < 25 * 25)
		return 1;
	if (d2 < 29 * 29)
		return 2;
	return 0;
}

Bytes makeIconBlock()
{
	static const std::uint8_t kHead[] = {
	    1, 2, 0xff, 0xff, 0xff, 0xff, 0xcc, 0x00, 0x00, 0x00, 0x00,
	};
	Writer w;
	w.raw(kHead, sizeof kHead);
	for (int y = 0; y < kIconSide; y++)
		for (int x = 0; x < kIconSide; x += 2)
			w.u8(static_cast<std::uint8_t>(iconPixel(x, y) << 4 | iconPixel(x + 1, y)));
	return w.take();
}

struct ErrorName {
	std::uint16_t major;
	std::uint16_t minor;
	const char *text;
};

constexpr ErrorName kErrorNames[] = {
    {0, 0, "OK"},
    {1, 4, "Operation is unimplemented"},
    {1, 10, "Data is corrupt"},
    {1, 13, "An item with the same identifier already exists"},
    {1, 20, "Access Denied"},
    {2, 101, "Not enough memory"},
    {3, 102, "No such file or folder"},
    {3, 103, "No such file"},
    {3, 104, "No such folder"},
    {3, 106, "Expected a file, but got something else"},
    {3, 107, "Expected a folder, but got something else"},
    {3, 115, "A file or folder already exists with the same name"},
    {3, 118, "Invalid file or folder name"},
    {4, 103, "Invalid network address"},
    {4, 106, "Remote host terminated connection"},
    {4, 107, "Remote host refused connection"},
    {4, 108, "Connection timed out"},
    {4, 109, "Connection aborted for unknown reason"},
    {4, 119, "Banned for flooding"},
    {5, 101, "Failed to open sound output"},
    {5, 102, "Failed to open sound input"},
    {100, 3, "The server allows only one download at a time"},
};

} // namespace

const Bytes &defaultIconBlock()
{
	static const Bytes block = makeIconBlock();
	return block;
}

std::vector<std::uint32_t> decodeIcon(View block)
{
	constexpr std::size_t pixels = kIconSide * kIconSide;
	const std::optional<std::uint8_t> last = block.u8(1);
	if (!last)
		return {};
	const std::size_t entries = static_cast<std::size_t>(*last) + 1;
	const std::size_t bitmapAt = 2 + 3 * entries;
	const std::optional<View> palette = block.sub(2, 3 * entries);
	const std::optional<View> bitmap = block.tail(bitmapAt);
	if (!palette || !bitmap || (bitmap->size() != pixels && bitmap->size() != pixels / 2))
		return {};
	const bool packed = bitmap->size() == pixels / 2;
	const std::uint8_t *map = bitmap->data();
	const std::uint8_t *rgb = palette->data();

	std::vector<std::uint32_t> out(pixels, 0);
	for (std::size_t i = 0; i < pixels; i++) {
		const std::size_t index =
		    packed ? (i % 2 == 0 ? map[i / 2] >> 4 : map[i / 2] & 0x0f) : map[i];
		if (index < entries)
			out[i] = static_cast<std::uint32_t>(rgb[3 * index]) << 16 |
			         static_cast<std::uint32_t>(rgb[3 * index + 1]) << 8 | rgb[3 * index + 2];
	}
	return out;
}

Bytes buildSetIdentity(const Identity &identity)
{
	const bool own = !identity.icon.empty() && identity.icon.size() <= kIconBlockMax;
	const Bytes &icon = own ? identity.icon : defaultIconBlock();
	const std::string_view name = std::string_view(identity.name).substr(0, kIdentityNameMax);

	Writer w(kUserHead);
	w.setU32(0x08, identity.dccPort);
	w.setU16(0x0c, static_cast<std::uint16_t>(icon.size()));
	w.setRaw(0x0e, identity.foreground.data(), identity.foreground.size());
	w.setRaw(0x11, identity.background.data(), identity.background.size());
	w.setU16(0x18, static_cast<std::uint16_t>(name.size()));
	w.raw(icon);
	w.str(name);
	return w.take();
}

std::optional<std::pair<UserRecord, std::size_t>> parseUserRecord(View payload, std::size_t off)
{
	const std::optional<View> head = payload.sub(off, kUserHead);
	if (!head)
		return std::nullopt;
	const std::uint8_t *p = head->data();
	const std::size_t iconLen = loadBe16(p + 0x0c);
	const std::size_t nameLen = loadBe16(p + 0x18);
	const std::size_t statusLen = p[0x1a];
	const std::size_t extraLen = p[0x1b];
	const std::size_t declared = kUserHead + iconLen + nameLen + statusLen + extraLen;
	if (!payload.has(off, declared))
		return std::nullopt;

	UserRecord r;
	r.id = loadBe32(p);
	r.dccPort = loadBe32(p + 0x08);
	std::memcpy(r.foreground.data(), p + 0x0e, r.foreground.size());
	std::memcpy(r.background.data(), p + 0x11, r.background.size());
	const std::uint8_t *s = p + kUserHead;
	r.icon.assign(s, s + iconLen);
	s += iconLen;
	r.name = wireText(s, nameLen);
	s += nameLen;
	r.status = wireText(s, statusLen);
	s += statusLen;
	r.extra = wireText(s, extraLen);
	return std::make_pair(std::move(r), round4(declared));
}

UserList parseUserList(View payload)
{
	UserList list;
	std::size_t off = 0;
	bool broken = false;
	while (payload.has(off, kUserHead)) {
		auto record = parseUserRecord(payload, off);
		if (!record) {
			broken = true;
			break;
		}
		list.users.push_back(std::move(record->first));
		off += record->second;
	}
	if (broken || (list.users.empty() && !payload.empty()) || off != payload.size())
		list.clean = false;
	return list;
}

std::optional<std::uint32_t> parseUserDeparted(View payload)
{
	return payload.u32(0);
}

std::optional<ServerInfo> parseServerInfo(View payload)
{
	if (!payload.has(0, kServerInfoHead))
		return std::nullopt;
	const std::uint8_t *p = payload.data();
	ServerInfo info;
	std::memcpy(info.transferKey.data(), p, info.transferKey.size());
	const std::uint32_t port = loadBe32(p + 0x20);
	info.transferPort = port <= 0xffff ? static_cast<std::uint16_t>(port) : 0;
	info.userId = loadBe32(p + 0x24);
	info.version = loadBe16(p + 0x28);

	std::string *const strings[] = {&info.name, &info.description, &info.hostname};
	std::size_t at = kServerInfoHead;
	for (std::size_t i = 0; i < 3; i++) {
		const std::size_t n = p[0x48 + i];
		if (!payload.has(at, n))
			return std::nullopt;
		*strings[i] = wireText(p + at, n);
		at += n;
	}
	return info;
}

std::optional<std::string> parseGreeting(View payload)
{
	const std::optional<View> text = payload.tail(kGreetingHead);
	if (!text)
		return std::nullopt;
	return wireText(*text);
}

Bytes buildJoinChat(std::uint32_t chatId)
{
	Writer w;
	w.u32(chatId);
	w.u32(0);
	return w.take();
}

Bytes buildLeaveChat(std::uint32_t chatId)
{
	Writer w;
	w.u32(chatId);
	return w.take();
}

std::optional<ChatWindowInfo> parseChatWindowInfo(View payload)
{
	if (!payload.has(0, kChatWindowHead))
		return std::nullopt;
	const std::uint8_t *p = payload.data();
	const std::size_t count = loadBe16(p + 0x16);
	const std::size_t nameLen = p[0x20];
	const std::size_t nameAt = kChatWindowHead + 4 * count;
	if (!payload.has(nameAt, nameLen))
		return std::nullopt;

	ChatWindowInfo info;
	info.timestamp = loadBe64(p);
	info.chatId = loadBe32(p + 0x08);
	info.flags = loadBe16(p + 0x14);
	info.members.reserve(count);
	for (std::size_t i = 0; i < count; i++)
		info.members.push_back(loadBe32(p + kChatWindowHead + 4 * i));
	info.name = wireText(p + nameAt, nameLen);
	return info;
}

std::optional<ChatUser> parseChatUser(View payload)
{
	if (!payload.has(0, 8))
		return std::nullopt;
	ChatUser u;
	u.chatId = loadBe32(payload.data());
	u.userId = loadBe32(payload.data() + 4);
	return u;
}

Bytes buildChatText(std::uint32_t chatId, std::string_view text)
{
	Writer w;
	w.u32(chatId);
	w.zeros(8);
	w.str(text);
	return w.take();
}

std::optional<ChatText> parseChatText(View payload)
{
	if (!payload.has(0, kChatTextHead))
		return std::nullopt;
	const std::uint8_t *p = payload.data();
	ChatText t;
	t.chatId = loadBe32(p);
	t.senderId = loadBe32(p + 4);
	t.flags = loadBe32(p + 8);
	t.text = wireText(p + kChatTextHead, payload.size() - kChatTextHead);
	return t;
}

Bytes buildPrivateMessage(std::uint32_t userId, std::string_view text)
{
	Writer w(kPrivateHead);
	w.setU32(0, userId);
	w.str(text.substr(0, kPrivateMessageMax));
	return w.take();
}

std::optional<PrivateMessage> parsePrivateMessage(View payload)
{
	if (payload.size() <= kPrivateHead)
		return std::nullopt;
	PrivateMessage m;
	m.from = loadBe32(payload.data());
	m.text = wireText(payload.data() + kPrivateHead, payload.size() - kPrivateHead);
	return m;
}

std::string ErrorReply::message() const
{
	for (const ErrorName &e : kErrorNames)
		if (e.major == major && e.minor == minor)
			return e.text;
	return "error " + std::to_string(major) + "/" + std::to_string(minor);
}

std::optional<ErrorReply> parseError(View payload)
{
	if (!payload.has(0, kErrorLen))
		return std::nullopt;
	const std::uint8_t *p = payload.data();
	ErrorReply e;
	e.major = loadBe16(p);
	e.minor = loadBe16(p + 2);
	e.opcode = loadBe32(p + 4);
	return e;
}

} // namespace proto
} // namespace kdx
