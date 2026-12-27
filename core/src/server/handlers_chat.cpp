#include "server/chat_wire.hpp"
#include "server/chats.hpp"
#include "server/handlers.hpp"

#include <algorithm>

namespace kdx {
namespace srv {
namespace {

using Room = Chats::Room;
using Kind = Chats::Kind;
using Mask = Chats::Mask;

std::string shown(const std::string &bytes, std::size_t limit = 40)
{
	return logSafe(wireText(reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()),
	               limit);
}

std::string who(const Session &s)
{
	return logSafe(s.login(), 32);
}

void onDisconnect(Session &s, const Request &r)
{
	if (!s.may(priv::kDisconnectUsers))
		return s.refuse(r, err::kDenied);
	const std::optional<chat::Disconnect> d = chat::parseDisconnect(r.payload);
	if (!d)
		return s.refuse(r, err::kInvalid);
	if (d->userId == s.id())
		return s.refuse(r, err::kDenied);
	Hub &hub = s.hub();
	Session *victim = hub.session(d->userId);
	if (!victim)
		return s.refuse(r, err::kNoSuch);
	if (victim->may(priv::kCannotBeDisconnected) && !s.may(priv::kProtectedAccount))
		return s.refuse(r, err::kDenied);

	if (!d->quiet)
		victim->push(chat::op::kDisconnectMessage, chat::buildDisconnectMessage(d->message, s.login()));
	std::string line = who(s) + " disconnected " + who(*victim);
	if (d->banSeconds != 0)
		line += hub.ban(victim->address(), d->banSeconds)
		            ? " and banned " + victim->address() + " for " +
		                  std::to_string(d->banSeconds) + " s"
		            : " and asked for a ban, but this machine is never banned";
	hub.log(line);
	victim->close("disconnected by " + who(s));
	s.done(r);
}

void onUserInfo(Session &s, const Request &r)
{
	if (!s.may(priv::kGetUserInfo))
		return s.refuse(r, err::kDenied);
	const std::optional<std::uint32_t> id = chat::parseId(r.payload);
	if (!id)
		return s.refuse(r, err::kInvalid);
	const Session *u = s.hub().session(*id);
	if (!u)
		return s.refuse(r, err::kNoSuch);
	chat::UserInfo info;
	info.userId = u->id();
	info.connected = unixSecondsToKdx(u->connectedAt());
	info.lastActive = unixSecondsToKdx(u->lastActive());
	info.address = u->address() + ":" + std::to_string(u->port());
	info.nickname = u->user().name;
	info.realName = u->account().realName;
	info.className = u->account().className;
	info.login = u->login();
	s.reply(r, chat::op::kUserInfo, chat::buildUserInfo(info));
}

void onBroadcast(Session &s, const Request &r)
{
	if (!s.may(priv::kDisconnectUsers))
		return s.refuse(r, err::kDenied);
	const std::optional<View> text = chat::parseBroadcast(r.payload);
	if (!text || text->empty())
		return s.refuse(r, err::kInvalid);
	const View kept(text->data(), std::min(text->size(), chat::kMaxText));
	Hub &hub = s.hub();
	hub.broadcast(chat::op::kBroadcast, chat::buildBroadcast(s.id(), kept));
	hub.log(who(s) + " sent a broadcast");
	s.done(r);
}

void onCreatePrivateChat(Session &s, const Request &r)
{
	if (!s.may(priv::kCreatePrivateChat))
		return s.refuse(r, err::kDenied);
	const Room *room = s.hub().chats().createPrivate(s.id());
	if (!room) {
		s.hub().log(who(s) + " was refused a private chat: too many chats");
		return s.refuse(r, err::kDenied);
	}
	s.reply(r, chat::op::kPrivateChat,
	        chat::buildWindowInfo(0, room->id, room->flags, room->members, room->name));
}

void onDeleteChat(Session &s, const Request &r)
{
	if (!s.may(priv::kCreateModifyChats))
		return s.refuse(r, err::kDenied);
	const std::optional<std::uint32_t> id = chat::parseId(r.payload);
	if (!id)
		return s.refuse(r, err::kInvalid);
	if (*id == proto::kPublicChat)
		return s.refuse(r, err::kDenied);
	Hub &hub = s.hub();
	const Room *room = hub.chats().find(*id);
	if (!room)
		return s.refuse(r, err::kNoSuch);
	hub.log(who(s) + " deleted chat " + std::to_string(*id) + " (" + shown(room->name) + ")");
	const std::vector<std::uint32_t> members = hub.chats().remove(*id);
	s.done(r);
	const Bytes gone = chat::buildDeleted(*id);
	for (const std::uint32_t m : members)
		if (Session *member = hub.session(m))
			member->push(chat::op::kChatDeleted, gone);
}

void onJoinChat(Session &s, const Request &r)
{
	const std::optional<std::uint32_t> id = chat::parseId(r.payload);
	if (!id)
		return s.refuse(r, err::kInvalid);
	if (!s.may(priv::kJoinChat))
		return s.refuse(r, err::kDenied);
	Hub &hub = s.hub();
	Chats &chats = hub.chats();
	Room *room = chats.find(*id);
	if (!room || !room->mayEnter(s.id()))
		return s.refuse(r, err::kNoSuch);
	if (!chats.allows(s, *room, Mask::Join))
		return s.refuse(r, err::kDenied);
	const bool already = room->has(s.id());
	if (already && room->kind != Kind::Public)
		return s.refuse(r, err::kTaken);
	if (!already)
		room->members.push_back(s.id());
	s.reply(r, chat::op::kChatWindowInfo,
	        chat::buildWindowInfo(unixSecondsToKdx(hub.now()), room->id, room->flags, room->members,
	                              room->name));
	chat::tell(hub, *room, chat::op::kChatUserJoined, chat::buildChatUser(room->id, s.id()), &s);
}

void onLeaveChat(Session &s, const Request &r)
{
	const std::optional<std::uint32_t> id = chat::parseId(r.payload);
	if (!id)
		return s.refuse(r, err::kInvalid);
	Hub &hub = s.hub();
	const bool left = hub.chats().leave(*id, s.id());
	s.done(r);
	if (!left)
		return;
	if (const Room *room = hub.chats().find(*id))
		chat::tell(hub, *room, chat::op::kChatUserDeparted, chat::buildChatUser(*id, s.id()));
}

void onChatText(Session &s, const Request &r)
{
	const std::optional<std::uint32_t> addressed = chat::parseChatTextChat(r.payload);
	if (!addressed)
		return s.refuse(r, err::kInvalid);
	const std::uint32_t id = *addressed == 0 ? proto::kPublicChat : *addressed;
	if (!s.may(priv::kSendChat))
		return s.refuse(r, err::kDenied);
	Hub &hub = s.hub();
	const Room *room = hub.chats().find(id);
	if (!room || !room->has(s.id()) || !hub.chats().allows(s, *room, Mask::Send))
		return s.refuse(r, err::kDenied);
	s.done(r);
	chat::tell(hub, *room, chat::op::kChatText,
	           chat::relayChatText(r.payload, id, s.id(), chat::kMaxText));
}

void onSetChatTopic(Session &s, const Request &r)
{
	const std::optional<chat::TopicRequest> t = chat::parseSetTopic(r.payload);
	if (!t)
		return s.unanswered(r);
	if (!s.may(priv::kSetChatTopic))
		return s.refuse(r, err::kDenied);
	Hub &hub = s.hub();
	Room *room = hub.chats().find(t->chatId);
	if (!room || !room->has(s.id()))
		return s.unanswered(r);
	if (!hub.chats().allows(s, *room, Mask::Topic))
		return s.refuse(r, err::kDenied);
	room->topic = t->topic;
	s.unanswered(r);
	chat::tell(hub, *room, chat::op::kChatTopicChanged,
	           chat::buildTopicChanged(unixSecondsToKdx(hub.now()), room->id, s.id(), room->topic,
	                                   s.user().name));
}

void onChatInvite(Session &s, const Request &r)
{
	const std::optional<chat::InviteRequest> invite = chat::parseInvite(r.payload);
	if (!invite)
		return s.refuse(r, err::kInvalid);
	Hub &hub = s.hub();
	Room *room = hub.chats().find(invite->chatId);
	if (!room || !room->has(s.id()))
		return s.refuse(r, err::kDenied);
	std::vector<Session *> to;
	for (const std::uint32_t id : invite->users) {
		if (id == s.id() || room->has(id))
			continue;
		Session *u = hub.session(id);
		if (u && std::find(to.begin(), to.end(), u) == to.end())
			to.push_back(u);
	}
	if (room->kind == Kind::Private)
		for (const Session *u : to)
			if (!room->mayEnter(u->id()))
				room->invited.push_back(u->id());
	s.unanswered(r);
	const Bytes invitation = chat::buildInvitation(room->id, s.id(),
	                                               static_cast<std::uint32_t>(to.size()), room->name);
	for (Session *u : to)
		u->push(chat::op::kChatInvitation, invitation);
}

void onChatList(Session &s, const Request &r)
{
	Chats &chats = s.hub().chats();
	const bool operatorView = s.may(priv::kCreateModifyChats);
	std::vector<chat::ListEntry> list;
	for (const auto &room : chats.rooms()) {
		const bool listed = room->kind == Kind::Private
		                        ? room->mayEnter(s.id())
		                        : operatorView || chats.allows(s, *room, Mask::Join);
		if (!listed)
			continue;
		chat::ListEntry e;
		e.chatId = room->id;
		e.flags = room->flags;
		e.members = static_cast<std::uint16_t>(std::min<std::size_t>(room->members.size(), 0xffff));
		e.name = room->name;
		e.description = room->description;
		list.push_back(e);
	}
	s.reply(r, chat::op::kChatList, chat::buildChatList(list));
}

void onCreateChat(Session &s, const Request &r)
{
	if (!s.may(priv::kCreateModifyChats))
		return s.refuse(r, err::kDenied);
	const std::optional<chat::Record> record = chat::parseRecord(r.payload);
	if (!record)
		return s.refuse(r, err::kInvalid);
	Room room;
	room.flags = record->flags;
	room.joinMask = record->joinMask;
	room.sendMask = record->sendMask;
	room.topicMask = record->topicMask;
	room.name = record->name.empty() ? "Chat" : record->name;
	room.description = record->description;
	Hub &hub = s.hub();
	const Room *made = hub.chats().createPermanent(std::move(room));
	if (!made) {
		hub.log(who(s) + " was refused a chat: too many chats");
		return s.refuse(r, err::kDenied);
	}
	hub.log(who(s) + " created chat " + std::to_string(made->id) + " (" + shown(made->name) + ")");
	s.done(r);
}

void onGetChat(Session &s, const Request &r)
{
	if (!s.may(priv::kCreateModifyChats))
		return s.refuse(r, err::kDenied);
	const std::optional<std::uint32_t> id = chat::parseId(r.payload);
	if (!id)
		return s.refuse(r, err::kInvalid);
	const Room *room = s.hub().chats().find(*id);
	if (!room)
		return s.refuse(r, err::kNoSuch);
	chat::Record record;
	record.chatId = room->id;
	record.joinMask = room->joinMask;
	record.sendMask = room->sendMask;
	record.topicMask = room->topicMask;
	record.flags = room->flags;
	record.name = room->name;
	record.description = room->description;
	s.reply(r, chat::op::kChatInfo, chat::buildRecord(record));
}

void onSetChat(Session &s, const Request &r)
{
	if (!s.may(priv::kCreateModifyChats))
		return s.refuse(r, err::kDenied);
	const std::optional<chat::Record> record = chat::parseRecord(r.payload);
	if (!record)
		return s.refuse(r, err::kInvalid);
	Hub &hub = s.hub();
	Room *room = hub.chats().find(record->chatId);
	if (!room)
		return s.refuse(r, err::kNoSuch);
	if (!record->name.empty())
		room->name = record->name;
	room->description = record->description;
	room->joinMask = record->joinMask;
	room->sendMask = record->sendMask;
	room->topicMask = record->topicMask;
	const std::uint16_t privateBit = room->kind == Kind::Private ? Chats::kFlagPrivate : 0;
	room->flags = static_cast<std::uint16_t>((record->flags & ~Chats::kFlagPrivate) | privateBit);
	hub.log(who(s) + " changed chat " + std::to_string(room->id) + " (" + shown(room->name) + ")");
	s.done(r);
}

void onPrivateMessage(Session &s, const Request &r)
{
	const std::optional<std::uint32_t> target = chat::parsePrivateMessageTarget(r.payload);
	if (!target)
		return s.refuse(r, err::kInvalid);
	if (!s.may(priv::kSendMessages))
		return s.refuse(r, err::kDenied);
	Session *to = s.hub().session(*target);
	if (!to)
		return s.refuse(r, err::kNoSuch);
	to->push(chat::op::kPrivateMessage,
	         chat::relayPrivateMessage(r.payload, s.id(), proto::kPrivateMessageMax));
	s.done(r);
}

struct Route {
	std::uint32_t type;
	void (*handle)(Session &, const Request &);
};

constexpr Route kRoutes[] = {
    {chat::op::kDisconnectUser, onDisconnect},
    {chat::op::kGetUserInfo, onUserInfo},
    {chat::op::kSendBroadcast, onBroadcast},
    {chat::op::kCreatePrivateChat, onCreatePrivateChat},
    {chat::op::kDeleteChat, onDeleteChat},
    {chat::op::kJoinChat, onJoinChat},
    {chat::op::kLeaveChat, onLeaveChat},
    {chat::op::kSendChatText, onChatText},
    {chat::op::kSetChatTopic, onSetChatTopic},
    {chat::op::kChatInvite, onChatInvite},
    {chat::op::kGetChatList, onChatList},
    {chat::op::kCreateChat, onCreateChat},
    {chat::op::kGetChat, onGetChat},
    {chat::op::kSetChat, onSetChat},
    {chat::op::kSendPrivateMessage, onPrivateMessage},
};

} // namespace

bool handleChat(Session &session, const Request &request)
{
	for (const Route &route : kRoutes)
		if (route.type == request.type) {
			route.handle(session, request);
			return true;
		}
	return false;
}

} // namespace srv
} // namespace kdx
