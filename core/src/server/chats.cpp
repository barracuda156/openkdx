#include "server/chats.hpp"

#include "server/chat_wire.hpp"

#include <algorithm>
#include <ctime>
#include <random>

namespace kdx {
namespace srv {
namespace {

constexpr std::uint32_t kPublicId = proto::kPublicChat;
constexpr std::uint32_t kAdminLoungeId = 3;
constexpr std::uint32_t kLastStockId = 3;

bool contains(const std::vector<std::uint32_t> &ids, std::uint32_t id)
{
	return std::find(ids.begin(), ids.end(), id) != ids.end();
}

bool erase(std::vector<std::uint32_t> &ids, std::uint32_t id)
{
	const auto at = std::find(ids.begin(), ids.end(), id);
	if (at == ids.end())
		return false;
	ids.erase(at);
	return true;
}

std::uint32_t seed()
{
	std::uint32_t s = 0;
	try {
		std::random_device device;
		s = device();
	} catch (...) {
	}
	s ^= static_cast<std::uint32_t>(std::time(nullptr));
	return s != 0 ? s : 0x9e3779b9;
}

Chats::Room stockRoom(std::uint32_t id, const char *name, const char *description,
                      std::uint32_t masks)
{
	Chats::Room r;
	r.id = id;
	r.kind = id == kPublicId ? Chats::Kind::Public : Chats::Kind::Permanent;
	r.name = name;
	r.description = description;
	r.joinMask = r.sendMask = r.topicMask = masks;
	return r;
}

} // namespace

bool Chats::Room::has(std::uint32_t session) const
{
	return contains(members, session);
}

bool Chats::Room::mayEnter(std::uint32_t session) const
{
	return kind != Kind::Private || owner == session || contains(invited, session) ||
	       has(session);
}

Chats::Chats() : random_(seed())
{
	insert(std::make_unique<Room>(stockRoom(kPublicId, "Public Chat", "For all users", kEveryClass)));
	insert(std::make_unique<Room>(
	    stockRoom(kAdminLoungeId, "Admin Lounge", "For the administrators only!", kClassZero)));
}

void Chats::userJoined(Session &session)
{
	Room *pub = find(kPublicId);
	if (pub && !pub->has(session.id()))
		pub->members.push_back(session.id());
}

void Chats::userLeft(Session &session)
{
	const std::uint32_t id = session.id();
	std::vector<std::uint32_t> emptied;
	for (const auto &room : rooms_) {
		erase(room->invited, id);
		if (!erase(room->members, id))
			continue;
		if (room->members.empty() && room->kind == Kind::Private)
			emptied.push_back(room->id);
		else
			chat::tell(session.hub(), *room, chat::op::kChatUserDeparted,
			           chat::buildChatUser(room->id, id));
	}
	for (const std::uint32_t chatId : emptied)
		remove(chatId);
}

void Chats::setClassOf(ClassOf classOf)
{
	classOf_ = std::move(classOf);
}

bool Chats::allows(const Session &session, const Room &room, Mask which) const
{
	const std::uint32_t mask = which == Mask::Join   ? room.joinMask
	                           : which == Mask::Send ? room.sendMask
	                                                 : room.topicMask;
	if (mask == kEveryClass || session.may(priv::kProtectedAccount))
		return true;
	const std::optional<std::uint8_t> cls = classOf_ ? classOf_(session) : std::nullopt;
	return cls && chat::classAllowed(mask, *cls);
}

Chats::Room *Chats::find(std::uint32_t id)
{
	const auto at = std::lower_bound(rooms_.begin(), rooms_.end(), id,
	                                 [](const auto &r, std::uint32_t v) { return r->id < v; });
	return at != rooms_.end() && (*at)->id == id ? at->get() : nullptr;
}

Chats::Room *Chats::createPrivate(std::uint32_t owner)
{
	if (rooms_.size() >= kMaxRooms)
		return nullptr;
	const std::size_t owned = std::count_if(rooms_.begin(), rooms_.end(), [&](const auto &r) {
		return r->kind == Kind::Private && r->owner == owner;
	});
	if (owned >= kMaxPrivatePerUser)
		return nullptr;
	auto room = std::make_unique<Room>();
	room->id = freshId();
	room->kind = Kind::Private;
	room->flags = kFlagPrivate;
	room->name = "Private " + std::to_string(++privateSerial_);
	room->owner = owner;
	room->members.push_back(owner);
	return insert(std::move(room));
}

Chats::Room *Chats::createPermanent(Room room)
{
	if (rooms_.size() >= kMaxRooms)
		return nullptr;
	room.id = freshId();
	room.kind = Kind::Permanent;
	room.flags = static_cast<std::uint16_t>(room.flags & ~kFlagPrivate);
	room.members.clear();
	room.owner = 0;
	room.invited.clear();
	return insert(std::make_unique<Room>(std::move(room)));
}

std::vector<std::uint32_t> Chats::remove(std::uint32_t id)
{
	if (id == kPublicId)
		return {};
	const auto at = std::find_if(rooms_.begin(), rooms_.end(),
	                             [&](const auto &r) { return r->id == id; });
	if (at == rooms_.end())
		return {};
	std::vector<std::uint32_t> members = std::move((*at)->members);
	rooms_.erase(at);
	return members;
}

bool Chats::leave(std::uint32_t chatId, std::uint32_t session)
{
	Room *room = find(chatId);
	if (!room || !erase(room->members, session))
		return false;
	if (room->members.empty() && room->kind == Kind::Private)
		remove(chatId);
	return true;
}

Chats::Room *Chats::insert(std::unique_ptr<Room> room)
{
	const auto at = std::lower_bound(rooms_.begin(), rooms_.end(), room->id,
	                                 [](const auto &r, std::uint32_t v) { return r->id < v; });
	return rooms_.insert(at, std::move(room))->get();
}

std::uint32_t Chats::freshId()
{
	for (;;) {
		random_ ^= random_ << 13;
		random_ ^= random_ >> 17;
		random_ ^= random_ << 5;
		if (random_ > kLastStockId && !find(random_))
			return random_;
	}
}

namespace chat {

bool classAllowed(std::uint32_t mask, std::uint8_t classId)
{
	return classId < 32 && (mask & (std::uint32_t(1) << (31 - classId))) != 0;
}

void tell(Hub &hub, const Chats::Room &room, std::uint32_t type, const Bytes &payload,
          const Session *except)
{
	for (const std::uint32_t id : room.members) {
		Session *s = hub.session(id);
		if (s && s != except)
			s->push(type, payload);
	}
}

} // namespace chat

} // namespace srv
} // namespace kdx
