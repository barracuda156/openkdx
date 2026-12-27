#include "server/chat_wire.hpp"

#include <algorithm>

namespace kdx {
namespace srv {
namespace chat {
namespace {

constexpr std::size_t kWindowHead = 0x24;
constexpr std::size_t kChatUserLen = 12;
constexpr std::size_t kChatTextHead = 12;
constexpr std::size_t kSetTopicHead = 0x0c;
constexpr std::size_t kTopicHead = 0x1c;
constexpr std::size_t kInviteHead = 0x10;
constexpr std::size_t kInvitationHead = 0x1c;
constexpr std::size_t kListHead = 0x14;
constexpr std::size_t kRecordHead = 0x30;
constexpr std::size_t kDisconnectHead = 0x18;
constexpr std::size_t kUserInfoHead = 0x44;
constexpr std::size_t kBroadcastHead = 0x10;
constexpr std::size_t kBroadcastOutHead = 28;
constexpr std::size_t kPrivateHead = 0x10;
constexpr std::size_t kMaxMembers = 0xffff;

std::string_view cut(std::string_view s, std::size_t max = kMaxString)
{
	return s.substr(0, std::min(s.size(), max));
}

std::string bytesOf(View v)
{
	return std::string(reinterpret_cast<const char *>(v.data()), v.size());
}

void pad4(Writer &w)
{
	w.zeros(round4(w.size()) - w.size());
}

} // namespace

std::optional<std::uint32_t> parseId(View payload)
{
	return payload.u32(0);
}

Bytes buildWindowInfo(std::uint64_t when, std::uint32_t chatId, std::uint16_t flags,
                      const std::vector<std::uint32_t> &members, std::string_view name)
{
	const std::size_t count = std::min(members.size(), kMaxMembers);
	name = cut(name);
	Writer w(kWindowHead);
	w.setU64(0x00, when);
	w.setU32(0x08, chatId);
	w.setU16(0x14, flags);
	w.setU16(0x16, static_cast<std::uint16_t>(count));
	w.setU8(0x20, static_cast<std::uint8_t>(name.size()));
	for (std::size_t i = 0; i < count; i++)
		w.u32(members[i]);
	w.str(name);
	return w.take();
}

Bytes buildChatUser(std::uint32_t chatId, std::uint32_t userId)
{
	Writer w(kChatUserLen);
	w.setU32(0, chatId);
	w.setU32(4, userId);
	return w.take();
}

std::optional<std::uint32_t> parseChatTextChat(View payload)
{
	if (!payload.has(0, kChatTextHead))
		return std::nullopt;
	return payload.u32(0);
}

Bytes relayChatText(View request, std::uint32_t chatId, std::uint32_t senderId, std::size_t max)
{
	const std::size_t keep = std::min(request.size(), kChatTextHead + max);
	Bytes out(request.data(), request.data() + keep);
	out.resize(std::max(out.size(), kChatTextHead), 0);
	storeBe32(&out[0], chatId);
	storeBe32(&out[4], senderId);
	return out;
}

std::optional<TopicRequest> parseSetTopic(View payload)
{
	const std::optional<std::uint8_t> len = payload.u8(0x0a);
	if (!len)
		return std::nullopt;
	const std::optional<View> topic = payload.sub(kSetTopicHead, *len);
	if (!topic)
		return std::nullopt;
	TopicRequest r;
	r.chatId = *payload.u32(0);
	r.topic = bytesOf(*topic);
	return r;
}

Bytes buildTopicChanged(std::uint64_t when, std::uint32_t chatId, std::uint32_t userId,
                        std::string_view topic, std::string_view nickname)
{
	topic = cut(topic);
	nickname = cut(nickname);
	Writer w(kTopicHead);
	w.setU64(0x00, when);
	w.setU32(0x08, chatId);
	w.setU32(0x0c, userId);
	w.setU8(0x18, static_cast<std::uint8_t>(topic.size()));
	w.setU8(0x19, static_cast<std::uint8_t>(nickname.size()));
	w.str(topic);
	w.str(nickname);
	return w.take();
}

std::optional<InviteRequest> parseInvite(View payload)
{
	if (!payload.has(0, kInviteHead))
		return std::nullopt;
	InviteRequest r;
	r.chatId = *payload.u32(0);
	const std::size_t declared = *payload.u16(0x08);
	const std::size_t held = (payload.size() - kInviteHead) / 4;
	const std::size_t count = std::min(declared, held);
	r.users.reserve(count);
	for (std::size_t i = 0; i < count; i++)
		r.users.push_back(*payload.u32(kInviteHead + 4 * i));
	return r;
}

Bytes buildInvitation(std::uint32_t chatId, std::uint32_t inviterId, std::uint32_t count,
                      std::string_view name)
{
	name = cut(name);
	Writer w(kInvitationHead);
	w.setU32(0x00, chatId);
	w.setU32(0x08, inviterId);
	w.setU32(0x0c, count);
	w.setU16(0x10, 1);
	w.setU8(0x19, static_cast<std::uint8_t>(name.size()));
	w.str(name);
	return w.take();
}

Bytes buildChatList(const std::vector<ListEntry> &chats)
{
	Writer w;
	w.u32(static_cast<std::uint32_t>(chats.size()));
	for (const ListEntry &c : chats) {
		const std::string_view name = cut(c.name);
		const std::string_view description = cut(c.description);
		const std::size_t at = w.size();
		w.zeros(kListHead);
		w.setU32(at + 0x00, c.chatId);
		w.setU32(at + 0x0c, c.flags);
		w.setU16(at + 0x10, c.members);
		w.setU8(at + 0x12, static_cast<std::uint8_t>(name.size()));
		w.setU8(at + 0x13, static_cast<std::uint8_t>(description.size()));
		w.str(name);
		w.str(description);
		pad4(w);
	}
	return w.take();
}

std::optional<Record> parseRecord(View payload)
{
	if (!payload.has(0, kRecordHead))
		return std::nullopt;
	const std::size_t nameLen = *payload.u8(0x2a);
	const std::size_t descriptionLen = *payload.u8(0x2b);
	const std::optional<View> name = payload.sub(kRecordHead, nameLen);
	const std::optional<View> description = payload.sub(kRecordHead + nameLen, descriptionLen);
	if (!name || !description)
		return std::nullopt;
	Record r;
	r.chatId = *payload.u32(0x00);
	r.joinMask = *payload.u32(0x14);
	r.sendMask = *payload.u32(0x18);
	r.topicMask = *payload.u32(0x1c);
	r.flags = *payload.u16(0x28);
	r.name = bytesOf(*name);
	r.description = bytesOf(*description);
	return r;
}

Bytes buildRecord(const Record &record)
{
	const std::string_view name = cut(record.name);
	const std::string_view description = cut(record.description);
	Writer w(kRecordHead);
	w.setU32(0x00, record.chatId);
	w.setU32(0x14, record.joinMask);
	w.setU32(0x18, record.sendMask);
	w.setU32(0x1c, record.topicMask);
	w.setU16(0x28, record.flags);
	w.setU8(0x2a, static_cast<std::uint8_t>(name.size()));
	w.setU8(0x2b, static_cast<std::uint8_t>(description.size()));
	w.str(name);
	w.str(description);
	return w.take();
}

Bytes buildDeleted(std::uint32_t chatId)
{
	Writer w;
	w.u32(chatId);
	w.u32(1);
	return w.take();
}

std::optional<Disconnect> parseDisconnect(View payload)
{
	if (!payload.has(0, kDisconnectHead))
		return std::nullopt;
	const std::optional<View> message = payload.sub(kDisconnectHead, *payload.u8(0x14));
	if (!message)
		return std::nullopt;
	Disconnect d;
	d.userId = *payload.u32(0x00);
	d.banSeconds = std::min(*payload.u32(0x08), kMaxBanSeconds);
	d.quiet = (*payload.u8(0x11) & 0x01) != 0;
	d.message = bytesOf(*message);
	return d;
}

Bytes buildDisconnectMessage(std::string_view message, std::string_view by)
{
	message = cut(message);
	by = cut(by);
	Writer w(kDisconnectHead);
	w.setU8(0x14, static_cast<std::uint8_t>(message.size()));
	w.setU8(0x15, static_cast<std::uint8_t>(by.size()));
	w.str(message);
	w.str(by);
	return w.take();
}

Bytes buildUserInfo(const UserInfo &info)
{
	static const std::size_t kLengthAt[] = {0x3b, 0x3d, 0x3f, 0x40, 0x41};
	const std::string_view strings[] = {
	    cut(info.address), cut(info.nickname), cut(info.realName), cut(info.login),
	    cut(info.className),
	};
	Writer w(kUserInfoHead);
	w.setU32(0x00, info.userId);
	w.setU64(0x08, info.connected);
	w.setU64(0x10, info.connected);
	w.setU64(0x18, info.lastActive);
	for (std::size_t i = 0; i < 5; i++) {
		w.setU8(kLengthAt[i], static_cast<std::uint8_t>(strings[i].size()));
		w.str(strings[i]);
	}
	pad4(w);
	return w.take();
}

std::optional<View> parseBroadcast(View payload)
{
	if (!payload.has(0, kBroadcastHead))
		return std::nullopt;
	return payload.tail(kBroadcastHead);
}

Bytes buildBroadcast(std::uint32_t senderId, View text)
{
	Writer w(kBroadcastOutHead);
	w.setU32(0, senderId);
	w.raw(text.data(), text.size());
	return w.take();
}

std::optional<std::uint32_t> parsePrivateMessageTarget(View payload)
{
	if (!payload.has(0, kPrivateHead + 1))
		return std::nullopt;
	return payload.u32(0);
}

Bytes relayPrivateMessage(View request, std::uint32_t senderId, std::size_t max)
{
	const std::size_t keep = std::min(request.size(), kPrivateHead + max);
	Bytes out(request.data(), request.data() + keep);
	out.resize(std::max(out.size(), kPrivateHead), 0);
	storeBe32(&out[0], senderId);
	return out;
}

} // namespace chat
} // namespace srv
} // namespace kdx
