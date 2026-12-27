#pragma once

#include "news.hpp"
#include "server/news_wire.hpp"
#include "server/session.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The newsgroups of a server and their messages, kept in one file.

namespace kdx {
namespace srv {

class NewsStore {
public:
	// Nothing is read yet.
	explicit NewsStore(const std::string &file);

	// A file that does not exist leaves one empty group, as a fresh server
	// has, and is not an error.
	bool load(std::string &error);

	// Everything above is relied on by other code and stays as it is.

	// The argument to the constructor is a folder: groups.txt in it lists the
	// groups, group-<id>.txt holds the messages of one. load() reads what it
	// can of damaged files and then returns false with the damage in error;
	// the store may be used and changed all the same. When a file could not
	// be read at all, every change is refused.

	static constexpr std::size_t kMaxGroups = 256;
	static constexpr std::uint16_t kArchiveDefaultKb = 50;
	static constexpr std::uint16_t kArchiveMaxKb = 1024;
	static constexpr std::uint32_t kFirstMessage = 2;
	static constexpr std::uint8_t kAdminClass = 0;
	static constexpr std::uint8_t kGuestClass = 2;

	struct Group {
		std::uint32_t id = 0;
		std::string name;
		std::string description;
		std::uint32_t readMask = 0xffffffff; // bit 31 is account class 0
		std::uint32_t postMask = 0xffffffff;
		std::uint16_t archiveKb = kArchiveDefaultKb; // 0 is taken as kArchiveMaxKb
		std::array<std::uint8_t, 8> extra{};
		// The newest post's KDX time; deleting it leaves this as it was.
		std::uint64_t newest = 0;
		std::uint32_t nextMessage = kFirstMessage; // 0 once every id is spent
		std::vector<proto::NewsMessage> messages;  // oldest first
	};

	// In id order. Pointers and references are good until the next change.
	const std::vector<Group> &groups() const { return groups_; }
	const Group *group(std::uint32_t id) const;
	const proto::NewsMessage *message(std::uint32_t group, std::uint32_t id) const;
	std::uint32_t nextGroup() const { return nextGroup_; }

	// The changes. Each is on disk before it returns. When it fails, nothing
	// has changed, and when the failure was the disk's, the answer is
	// kStoreFailed and error has a sentence for the operator.
	static constexpr ErrorCode kStoreFailed{2, 101};

	// Takes the name, description, masks, archive size and extra bytes; the
	// new group's id goes into id.
	ErrorCode createGroup(const news::GroupInfo &settings, std::uint32_t &id, std::string &error);
	// The same for settings.id. An empty name leaves the name as it was.
	ErrorCode setGroup(const news::GroupInfo &settings, std::string &error);
	ErrorCode deleteGroup(std::uint32_t id, std::string &error);
	// Gives message its id and group, adds it and drops the oldest messages
	// until the group fits its archive size again; one message is always kept.
	ErrorCode post(std::uint32_t group, proto::NewsMessage &message, std::string &error);
	ErrorCode deleteMessage(std::uint32_t group, std::uint32_t id, std::string &error);

	// Which account class a session is in, for the groups' masks. Without
	// this, or when it answers nothing, the masks are not applied.
	using ClassOf = std::function<std::optional<std::uint8_t>(const Session &)>;
	void setClassOf(ClassOf classOf) { classOf_ = std::move(classOf); }
	std::optional<std::uint8_t> classOf(const Session &session) const;

private:
	std::string groupsFile() const;
	std::string messagesFile(std::uint32_t group) const;
	bool usable(std::string &error) const;
	bool saveGroups(std::uint32_t nextGroup, const std::vector<const Group *> &list,
	                std::string &error);
	bool saveMessages(const Group &g, std::uint32_t nextMessage, std::uint64_t newest,
	                  std::size_t from, std::size_t omit, const proto::NewsMessage *added,
	                  std::string &error);

	std::string folder_;
	std::vector<Group> groups_;
	std::uint32_t nextGroup_ = 2; // 0 once every id is spent
	bool loaded_ = false;
	bool readable_ = true;
	ClassOf classOf_;
};

namespace priv {
// The vendor's bit for this is not known; kadex's server asks for this one.
constexpr Privilege kCreateModifyNewsgroups = kViewClassList;
} // namespace priv

} // namespace srv
} // namespace kdx
