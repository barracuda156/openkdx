#pragma once

#include "bytes.hpp"
#include "messages.hpp"
#include "server/privileges.hpp"

#include <kdx/server.hpp>

#include <cstdint>
#include <string>
#include <vector>

// What the code that answers requests sees of the server: the session a
// request came in on, and the hub that knows every session and every store.
// Everything runs on the server's one thread; nothing here is locked, and
// nothing may block for long.

namespace kdx {
namespace srv {

class Accounts;
class Share;
class NewsStore;
class Chats;
class Hub;

// A frame's payload must not exceed this on a login connection.
constexpr std::uint32_t kMaxControlPayload = 64 << 10;

struct Request {
	std::uint32_t ref = 0;
	std::uint32_t type = 0;
	View payload; // valid until the handler returns
};

struct ErrorCode {
	std::uint16_t major = 0;
	std::uint16_t minor = 0;

	bool ok() const { return major == 0 && minor == 0; }
};

namespace err {
constexpr ErrorCode kOk{0, 0};
constexpr ErrorCode kInvalid{1, 2};       // the request or a field in it is invalid
constexpr ErrorCode kUnimplemented{1, 4}; // "Operation is unimplemented"
constexpr ErrorCode kNoSuch{1, 12};       // the thing named does not exist
constexpr ErrorCode kTaken{1, 13};        // the name is in use
constexpr ErrorCode kDenied{1, 20};       // "Access Denied"
constexpr ErrorCode kNoItem{3, 102};      // "No such file or folder"
constexpr ErrorCode kNoFile{3, 103};
constexpr ErrorCode kNoFolder{3, 104};
constexpr ErrorCode kNotFile{3, 106};     // "Expected file, but got something else"
constexpr ErrorCode kNotFolder{3, 107};   // "Expected folder, but got something else"
constexpr ErrorCode kExists{3, 115};      // a file or folder has this name already
constexpr ErrorCode kBadName{3, 118};     // "Invalid file/folder name"
} // namespace err

// The account behind a session.
struct AccountInfo {
	std::uint8_t classId = 0;
	std::string className;
	std::string realName;
};

// The payload of a type 1 frame: eight bytes for 0/0, twenty-four otherwise.
Bytes buildError(ErrorCode code, std::uint32_t opcode);

// One logged-in user.
class Session {
public:
	virtual ~Session() = default;

	virtual std::uint32_t id() const = 0;
	// The account's login name.
	virtual const std::string &login() const = 0;
	virtual const AccountInfo &account() const = 0;
	// As the user list shows this user. The id is id().
	virtual const proto::UserRecord &user() const = 0;
	// The caller's IP address as text, and its port.
	virtual const std::string &address() const = 0;
	virtual std::uint16_t port() const = 0;
	// Unix times.
	virtual std::int64_t connectedAt() const = 0;
	virtual std::int64_t lastActive() const = 0;

	virtual const PrivBits &privileges() const = 0;
	bool may(Privilege p) const { return has(privileges(), p); }

	// A request gets exactly one of these four. A handler that returns
	// without any of them has the request answered with 0/0 for it.
	virtual void reply(const Request &to, std::uint32_t type, const Bytes &payload) = 0;
	virtual void done(const Request &to) = 0; // 0/0
	virtual void refuse(const Request &to, ErrorCode code) = 0;
	// The request is answered by a push or by nothing at all.
	virtual void unanswered(const Request &to) = 0;

	// A frame nobody asked for.
	virtual void push(std::uint32_t type, const Bytes &payload) = 0;

	// Ends the session once what is queued for it has been sent. The session
	// stays valid until the handler returns.
	virtual void close(const std::string &why) = 0;

	virtual Hub &hub() = 0;
};

class Hub {
public:
	virtual ~Hub() = default;

	virtual const ServerConfig &config() const = 0;
	virtual Accounts &accounts() = 0;
	virtual Share &share() = 0;
	virtual NewsStore &news() = 0;
	virtual Chats &chats() = 0;

	// Nothing when there is no such user.
	virtual Session *session(std::uint32_t id) = 0;
	// Everybody logged in, oldest login first. The pointers are good until
	// the handler returns.
	virtual std::vector<Session *> sessions() = 0;

	// A push to everybody, but for one.
	virtual void broadcast(std::uint32_t type, const Bytes &payload,
	                       const Session *except = nullptr) = 0;

	// Call after an account or a class changed. Every session gets its
	// privileges again; one whose account is gone or may no longer log in is
	// closed.
	virtual void accountsChanged() = 0;
	// Tells everybody that this user's record changed, with a 102.
	virtual void announceUser(Session &session) = 0;
	// Turns callers from this address away for so long. False: the address is
	// this machine's own, which is never banned.
	virtual bool ban(const std::string &address, std::uint32_t seconds) = 0;

	// One line for the operator. Text that came off the network goes
	// through logSafe() first.
	virtual void log(const std::string &line) = 0;
	virtual std::int64_t now() const = 0; // Unix time
};

// Text from a stranger made fit for a log line: control bytes replaced, cut
// at limit bytes.
std::string logSafe(const std::string &text, std::size_t limit = 64);

} // namespace srv
} // namespace kdx
