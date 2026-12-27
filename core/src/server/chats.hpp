#pragma once

#include "server/session.hpp"

// The chats of a server: the public one and those users open.

namespace kdx {
namespace srv {

class Chats {
public:
	Chats();

	// A user has logged in and been sent the user list, the server's
	// description and the welcome text.
	void userJoined(Session &session);
	// A user is leaving. Everybody is told with a 104 right after this.
	void userLeft(Session &session);

	// Everything above is relied on by other code and stays as it is.

	static constexpr std::size_t kMaxRooms = 256;
	static constexpr std::size_t kMaxPrivatePerUser = 16;
	static constexpr std::uint32_t kEveryClass = 0xffffffff;
	static constexpr std::uint32_t kClassZero = 0x80000000;
	static constexpr std::uint16_t kFlagPrivate = 1;
	static constexpr std::uint16_t kFlagVoice = 2;

	enum class Kind { Public, Permanent, Private };
	enum class Mask { Join, Send, Topic };

	struct Room {
		std::uint32_t id = 0;
		Kind kind = Kind::Permanent;
		std::uint16_t flags = 0;
		std::uint32_t joinMask = kEveryClass;
		std::uint32_t sendMask = kEveryClass;
		std::uint32_t topicMask = kEveryClass;
		// As the client sent them, byte for byte.
		std::string name;
		std::string description;
		std::string topic;
		std::vector<std::uint32_t> members; // session ids, in the order they came in
		// A private room: who made it and who has been asked in.
		std::uint32_t owner = 0;
		std::vector<std::uint32_t> invited;

		bool has(std::uint32_t session) const;
		// Always true but for a private room the session was not asked into.
		bool mayEnter(std::uint32_t session) const;
	};

	// The account class of a session, which the rooms' masks name; nothing
	// when it is not known. Until one is set no class is known, and only a
	// mask that admits every class lets anybody through.
	using ClassOf = std::function<std::optional<std::uint8_t>(const Session &)>;
	void setClassOf(ClassOf classOf);
	// A protected account passes every mask.
	bool allows(const Session &session, const Room &room, Mask which) const;

	// The pointer is good until that room is removed.
	Room *find(std::uint32_t id);
	// In id order.
	const std::vector<std::unique_ptr<Room>> &rooms() const { return rooms_; }

	// Nothing past kMaxRooms, or past kMaxPrivatePerUser for this owner, who
	// is in the room when it is made.
	Room *createPrivate(std::uint32_t owner);
	// Given an id of its own; Permanent whatever the kind said.
	Room *createPermanent(Room room);
	// Who was in it. The public chat stays.
	std::vector<std::uint32_t> remove(std::uint32_t id);

	// False when the session was not in the room. A private room left empty
	// goes away; telling the others is the caller's.
	bool leave(std::uint32_t chatId, std::uint32_t session);

private:
	Room *insert(std::unique_ptr<Room> room);
	std::uint32_t freshId();

	std::vector<std::unique_ptr<Room>> rooms_;
	std::uint32_t privateSerial_ = 0;
	std::uint32_t random_ = 0;
	ClassOf classOf_;
};

namespace priv {
constexpr Privilege kCreateModifyChats{4, 0x04}; // gates 201, 217, 218 and 220
} // namespace priv

namespace chat {

bool classAllowed(std::uint32_t mask, std::uint8_t classId);

// To the members of a room but one.
void tell(Hub &hub, const Chats::Room &room, std::uint32_t type, const Bytes &payload,
          const Session *except = nullptr);

} // namespace chat

} // namespace srv
} // namespace kdx
