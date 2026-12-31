#include "channel.hpp"
#include "link.hpp"
#include "server/accounts.hpp"
#include "server/chats.hpp"
#include "server/files_wire.hpp"
#include "server/handlers.hpp"
#include "server/news_store.hpp"
#include "server/peer_link.hpp"
#include "server/share.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <iterator>
#include <map>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

namespace kdx {
namespace srv {
namespace {

namespace op = proto::op;

constexpr std::uint32_t kExtraServerInfo = 113;
constexpr std::uint32_t kExtraServerInfoReply = 114;
constexpr std::uint32_t kGetMyAddress = 115;
constexpr std::uint32_t kYourAddress = 116;
constexpr std::uint32_t kGetServerGreeting = 112;

constexpr std::uint16_t kVersionWord = 0x0654;
constexpr std::uint32_t kDepartedWord = 0x07000000;

constexpr std::size_t kLoginRead = 4096;
constexpr std::size_t kTransferRead = 64 * 1024;
constexpr std::size_t kFileChunk = 64 * 1024;
constexpr std::size_t kSendAhead = 256 * 1024; // of a download, queued at most
constexpr std::size_t kQueueMax = 4u << 20;    // a login that lets this pile up is too slow
constexpr std::size_t kNameMax = 255;
constexpr std::size_t kIconMax = 2 + 3 * 256 + 1024;

constexpr auto kHandshakeTime = std::chrono::seconds(30);
constexpr auto kStallTime = std::chrono::seconds(120);
constexpr auto kLingerTime = std::chrono::seconds(5);
constexpr auto kTick = std::chrono::seconds(1);
constexpr std::size_t kMaxBans = 1000;

// Requests a connection may send in a burst, and in a second after that. The
// transfer of a folder takes one or two for each small file.
constexpr int kLoginBurst = 80, kLoginRate = 20;
constexpr int kTransferBurst = 1000, kTransferRate = 250;

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

void prepare(int fd)
{
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	fcntl(fd, F_SETFD, FD_CLOEXEC);
}

// A name for the user list: no control bytes, cut between characters.
std::string tidyName(std::string name)
{
	for (char &c : name)
		if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f)
			c = ' ';
	if (name.size() > kNameMax) {
		std::size_t cut = kNameMax;
		while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xc0) == 0x80)
			cut--;
		name.resize(cut);
	}
	return name;
}

Bytes buildUserRecord(const proto::UserRecord &u)
{
	Writer w(0x1c);
	w.setU32(0x00, u.id);
	w.setU32(0x08, u.dccPort);
	w.setU16(0x0c, static_cast<std::uint16_t>(u.icon.size()));
	w.setRaw(0x0e, u.foreground.data(), u.foreground.size());
	w.setRaw(0x11, u.background.data(), u.background.size());
	w.setU16(0x18, static_cast<std::uint16_t>(u.name.size()));
	w.setU8(0x1a, static_cast<std::uint8_t>(u.status.size()));
	w.setU8(0x1b, static_cast<std::uint8_t>(u.extra.size()));
	w.raw(u.icon);
	w.str(u.name);
	w.str(u.status);
	w.str(u.extra);
	w.zeros(round4(w.size()) - w.size());
	return w.take();
}

Bytes buildServerInfo(const MasterKey &transferKey, std::uint32_t userId, const ServerConfig &c)
{
	const std::string_view strings[] = {
	    std::string_view(c.name).substr(0, 255),
	    std::string_view(c.description).substr(0, 255),
	    std::string_view(c.hostname).substr(0, 255),
	};
	Writer w(0x4c);
	w.setRaw(0x00, transferKey.data(), transferKey.size());
	w.setU32(0x24, userId); // the word before it would be a port for transfers
	w.setU16(0x28, kVersionWord);
	w.setU32(0x44, 2);
	for (std::size_t i = 0; i < 3; i++) {
		w.setU8(0x48 + i, static_cast<std::uint8_t>(strings[i].size()));
		w.str(strings[i]);
	}
	return w.take();
}

Bytes buildGreeting(const std::string &text)
{
	Writer w(4);
	w.str(text);
	return w.take();
}

Bytes buildDeparted(std::uint32_t id)
{
	Writer w;
	w.u32(id);
	w.u32(kDepartedWord);
	return w.take();
}

std::string hostSystem()
{
	utsname u{};
	if (uname(&u) != 0)
		return "unknown";
	return std::string(u.sysname) + " " + u.machine;
}

class Engine;
class Conn;

// How many requests a connection may still send for now.
class Budget {
public:
	Budget(int most, int perSecond) : most_(most), perSecond_(perSecond), left_(most) {}
	bool left() const { return left_ > 0; }
	void take() { left_--; }
	void refill(Clock::time_point now)
	{
		const auto seconds =
		    std::chrono::duration_cast<std::chrono::seconds>(now - refilled_).count();
		if (seconds <= 0)
			return;
		left_ = static_cast<int>(std::min<long long>(most_, left_ + seconds * perSecond_));
		refilled_ = now;
	}

private:
	int most_;
	int perSecond_;
	int left_;
	Clock::time_point refilled_ = Clock::now();
};

// What a connection is once its caller has been let in.
class Role {
public:
	virtual ~Role() = default;
	virtual bool frameHeader(const FrameHeader &header) = 0;
	virtual bool frameBody(const std::uint8_t *data, std::size_t size, bool last) = 0;
	virtual std::size_t readSize() const = 0;
	virtual bool wantsRead() const { return true; }
	// There is room in the output.
	virtual void pump() {}
	virtual void tick(Clock::time_point) {}
	// The connection is over.
	virtual void gone() {}
};

class Conn final : private FrameSink {
public:
	// Closing: what is queued still goes out. Lingering: our side is shut,
	// the caller's last bytes are read and dropped.
	enum class Phase { Live, Closing, Lingering, Dead };

	Conn(Engine &engine, int fd, std::string address, std::uint16_t port);
	~Conn() override;
	Conn(const Conn &) = delete;
	Conn &operator=(const Conn &) = delete;

	int fd() const { return fd_; }
	const std::string &address() const { return address_; }
	std::uint16_t port() const { return port_; }
	Phase phase() const { return phase_; }
	bool live() const { return phase_ == Phase::Live; }
	const std::string &reason() const { return reason_; }
	PeerLink &link() { return link_; }
	Role *role() { return role_.get(); }
	void setRole(std::unique_ptr<Role> role) { role_ = std::move(role); }
	Clock::time_point opened() const { return opened_; }
	Clock::time_point lastActivity() const { return lastActivity_; }

	bool wantsRead() const { return !live() || !role_ || role_->wantsRead(); }
	bool wantsWrite() const { return link_.outputSize() != 0; }

	void onReadable(Bytes &buffer);
	void flush();
	void tick(Clock::time_point now);
	// Ends the connection once its output is sent.
	void close(std::string why);
	// Ends it now.
	void drop(std::string why);
	// Checks that the caller is not being sent more than it takes.
	void queued();

private:
	bool frameHeader(const FrameHeader &header) override;
	bool frameBody(const std::uint8_t *data, std::size_t size, bool last) override;

	Engine &engine_;
	int fd_;
	std::string address_;
	std::uint16_t port_;
	PeerLink link_;
	std::unique_ptr<Role> role_;
	Phase phase_ = Phase::Live;
	std::string reason_;
	Clock::time_point opened_ = Clock::now();
	Clock::time_point lastActivity_ = opened_;
	Clock::time_point deadline_{};
};

class SessionRole final : public Role, public Session {
public:
	SessionRole(Engine &engine, Conn &conn, std::uint32_t id, const Account &account);

	const MasterKey &transferKey() const { return transferKey_; }
	// The account or its class may have changed.
	void adopt(const Account &account);
	bool leaving() const { return !conn_.live(); }
	bool loggedOut() const { return loggedOut_; }
	void setLoggedOut() { loggedOut_ = true; }
	Conn &conn() { return conn_; }

	// Role
	bool frameHeader(const FrameHeader &header) override;
	bool frameBody(const std::uint8_t *data, std::size_t size, bool last) override;
	std::size_t readSize() const override { return kLoginRead; }
	bool wantsRead() const override { return budget_.left(); }
	void tick(Clock::time_point now) override;
	void gone() override;

	// Session
	std::uint32_t id() const override { return user_.id; }
	const std::string &login() const override { return login_; }
	const AccountInfo &account() const override { return account_; }
	const proto::UserRecord &user() const override { return user_; }
	const std::string &address() const override { return conn_.address(); }
	std::uint16_t port() const override { return conn_.port(); }
	std::int64_t connectedAt() const override { return connectedAt_; }
	std::int64_t lastActive() const override { return lastActive_; }
	const PrivBits &privileges() const override { return privileges_; }
	void reply(const Request &to, std::uint32_t type, const Bytes &payload) override;
	void done(const Request &to) override;
	void refuse(const Request &to, ErrorCode code) override;
	void unanswered(const Request &to) override;
	void push(std::uint32_t type, const Bytes &payload) override;
	void close(const std::string &why) override { conn_.close(why); }
	Hub &hub() override;

private:
	std::string accountName() const;
	void dispatch();
	void onIdentity(const Request &r);

	Engine &engine_;
	Conn &conn_;
	std::string login_;
	AccountInfo account_;
	proto::UserRecord user_;
	PrivBits privileges_{};
	MasterKey transferKey_{};
	std::int64_t connectedAt_;
	std::int64_t lastActive_;
	bool loggedOut_ = false;

	FrameHeader header_;
	Bytes payload_;
	bool answered_ = false;
	Budget budget_{kLoginBurst, kLoginRate};
};

// Downloads and uploads, one after another, on a connection of their own. The
// original client moves a whole folder over one such connection, and sends
// the listings and new folders this takes over it too.
class TransferRole final : public Role {
public:
	TransferRole(Engine &engine, Conn &conn, std::uint32_t owner)
	    : engine_(engine), conn_(conn), owner_(owner)
	{
	}
	~TransferRole() override { release(); }

	std::uint32_t owner() const { return owner_; }

	bool frameHeader(const FrameHeader &header) override;
	bool frameBody(const std::uint8_t *data, std::size_t size, bool last) override;
	std::size_t readSize() const override { return kTransferRead; }
	bool wantsRead() const override { return step_ != Step::Request || budget_.left(); }
	void pump() override;
	void tick(Clock::time_point now) override;
	void gone() override { release(); }

private:
	enum class Step { Request, Sending, Receiving, Broken };

	// Lets go of the file being read or written.
	void release();
	// The connection goes on after a refusal, and ends after a failure.
	void refuse(ErrorCode code, const std::string &why);
	void fail(ErrorCode code, const std::string &why);
	void startOther(const Request &r);
	void startDownload(const Request &r);
	void startUpload(const Request &r);
	void endUpload();
	bool writeFile(const std::uint8_t *data, std::size_t size);

	Engine &engine_;
	Conn &conn_;
	std::uint32_t owner_;
	Step step_ = Step::Request;
	FrameHeader header_;
	Bytes small_;
	std::string what_;

	int file_ = -1;
	std::uint64_t left_ = 0;
	bool plain_ = false;

	UploadFile upload_;
	bool uploading_ = false;
	std::uint64_t expected_ = 0;
	std::uint64_t received_ = 0;
	std::uint64_t forkSize_ = 0;
	bool dataSeen_ = false;
	bool inFork_ = false;
	std::uint32_t uploadRef_ = 0;
	std::int64_t modified_ = 0;
	Budget budget_{kTransferBurst, kTransferRate};
};

class Engine final : public Server, public Hub {
public:
	Engine(const ServerConfig &config, std::function<void(const std::string &)> log)
	    : config_(config), log_(std::move(log))
	{
	}
	~Engine() override;

	// Server
	bool start(std::string &error) override;
	std::uint16_t port() const override { return port_; }
	void run() override;
	void stop() override
	{
		stopping_.store(true);
		wake_.signal();
	}

	// Hub
	const ServerConfig &config() const override { return config_; }
	Accounts &accounts() override { return *accounts_; }
	Share &share() override { return *share_; }
	NewsStore &news() override { return *news_; }
	Chats &chats() override { return *chats_; }
	Session *session(std::uint32_t id) override { return find(id); }
	std::vector<Session *> sessions() override;
	void broadcast(std::uint32_t type, const Bytes &payload, const Session *except) override;
	void accountsChanged() override;
	void announceUser(Session &session) override;
	bool ban(const std::string &address, std::uint32_t seconds) override;
	void log(const std::string &line) override
	{
		if (log_)
			log_(line);
	}
	std::int64_t now() const override { return static_cast<std::int64_t>(std::time(nullptr)); }

	// For the connections.
	const Account *accountOf(const hs::Opener &opener) const;
	std::optional<MasterKey> keyFor(const hs::Opener &opener);
	void admit(Conn &conn);
	SessionRole *find(std::uint32_t id);
	// Sees out every login whose connection is ending.
	void settle();

private:
	void acceptCallers();
	void tick();
	void sweep();
	void logout(SessionRole &session);
	unsigned transfersOf(std::uint32_t owner) const;
	void refreshAccounts();
	bool banned(const std::string &address) const;

	ServerConfig config_;
	std::function<void(const std::string &)> log_;
	std::unique_ptr<Accounts> accounts_;
	std::unique_ptr<Share> share_;
	std::unique_ptr<NewsStore> news_;
	std::unique_ptr<Chats> chats_;

	int listen_ = -1;
	std::uint16_t port_ = 0;
	WakePipe wake_;
	std::atomic<bool> stopping_{false};

	std::vector<std::unique_ptr<Conn>> conns_;
	std::map<std::uint32_t, SessionRole *> roster_; // by id, which is by age
	std::uint32_t nextUserId_ = 1;
	Clock::time_point lastTick_ = Clock::now();
	std::map<std::string, Clock::time_point> bans_; // address, and until when
	Clock::time_point acceptAfter_{}; // the system had no descriptor left for a caller
	std::uint32_t accountsSeen_ = 0;
	std::string accountsProblem_;
	Bytes buffer_;
};

// Conn

Conn::Conn(Engine &engine, int fd, std::string address, std::uint16_t port)
    : engine_(engine), fd_(fd), address_(std::move(address)), port_(port),
      link_([&engine](const hs::Opener &opener) { return engine.keyFor(opener); })
{
}

Conn::~Conn()
{
	::close(fd_);
}

void Conn::close(std::string why)
{
	if (phase_ != Phase::Live)
		return;
	phase_ = Phase::Closing;
	reason_ = std::move(why);
	deadline_ = Clock::now() + kHandshakeTime;
}

void Conn::drop(std::string why)
{
	if (phase_ == Phase::Dead)
		return;
	if (phase_ == Phase::Live)
		reason_ = std::move(why);
	phase_ = Phase::Dead;
}

void Conn::queued()
{
	if (live() && link_.outputSize() > kQueueMax)
		drop("it does not take what it is sent");
}

void Conn::onReadable(Bytes &buffer)
{
	if (phase_ == Phase::Dead)
		return;
	const std::size_t want = live() && role_ ? role_->readSize() : kLoginRead;
	ssize_t n;
	do
		n = recv(fd_, buffer.data(), std::min(want, buffer.size()), 0);
	while (n == -1 && errno == EINTR);
	if (n == -1) {
		if (errno != EAGAIN && errno != EWOULDBLOCK)
			drop(std::string("the connection broke: ") + std::strerror(errno));
		return;
	}
	if (n == 0) {
		drop(std::string());
		return;
	}
	if (!live())
		return;
	lastActivity_ = Clock::now();
	link_.input(buffer.data(), static_cast<std::size_t>(n), *this);
	if (!live())
		return;
	switch (link_.state()) {
	case PeerLink::State::Failed:
		drop(link_.error());
		break;
	case PeerLink::State::Refused:
		close(link_.error());
		break;
	case PeerLink::State::Open:
		if (!role_)
			engine_.admit(*this);
		break;
	default:
		break;
	}
}

bool Conn::frameHeader(const FrameHeader &header)
{
	if (!role_)
		engine_.admit(*this);
	return live() && role_ && role_->frameHeader(header);
}

bool Conn::frameBody(const std::uint8_t *data, std::size_t size, bool last)
{
	return live() && role_ && role_->frameBody(data, size, last);
}

void Conn::flush()
{
	// A download fills the queue again as it drains; a few rounds a turn
	// keep one fast reader from holding up everybody else.
	for (int round = 0; round < 4 && phase_ != Phase::Dead && phase_ != Phase::Lingering; round++) {
		bool blocked = false;
		while (link_.outputSize() != 0) {
			const ssize_t n = send(fd_, link_.output(), link_.outputSize(), kSendFlags);
			if (n > 0) {
				link_.consumeOutput(static_cast<std::size_t>(n));
				lastActivity_ = Clock::now();
				continue;
			}
			if (n == -1 && errno == EINTR)
				continue;
			if (n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
				blocked = true;
				break;
			}
			drop(std::string("the connection broke: ") + std::strerror(errno));
			return;
		}
		if (blocked)
			return;
		if (phase_ == Phase::Closing) {
			shutdown(fd_, SHUT_WR);
			phase_ = Phase::Lingering;
			deadline_ = Clock::now() + kLingerTime;
			return;
		}
		if (!role_)
			return;
		role_->pump();
		if (link_.outputSize() == 0)
			return;
	}
}

void Conn::tick(Clock::time_point now)
{
	switch (phase_) {
	case Phase::Live:
		if (!role_ && now - opened_ > kHandshakeTime)
			drop("it took too long to log in");
		else if (role_)
			role_->tick(now);
		break;
	case Phase::Closing:
	case Phase::Lingering:
		if (now > deadline_)
			phase_ = Phase::Dead;
		break;
	case Phase::Dead:
		break;
	}
}

// SessionRole

SessionRole::SessionRole(Engine &engine, Conn &conn, std::uint32_t id, const Account &account)
    : engine_(engine), conn_(conn), login_(account.login), connectedAt_(engine.now()),
      lastActive_(connectedAt_)
{
	adopt(account);
	user_.id = id;
	user_.name = accountName();
	user_.dccPort = 0;
	std::copy(account.key.begin(), account.key.begin() + 16, transferKey_.begin());
	randomBytes(transferKey_.data() + 16, 16);
}

Hub &SessionRole::hub()
{
	return engine_;
}

void SessionRole::adopt(const Account &account)
{
	const Accounts &accounts = engine_.accounts();
	account_.classId = account.classId;
	account_.className = accounts.className(account.classId);
	account_.realName = account.realName;
	privileges_ = accounts.effective(account);
}

// What a user is called who may not choose a name.
std::string SessionRole::accountName() const
{
	return tidyName(account_.realName.empty() ? login_ : account_.realName);
}

void SessionRole::reply(const Request &to, std::uint32_t type, const Bytes &payload)
{
	if (to.ref == header_.ref)
		answered_ = true;
	conn_.link().reply(to.ref, type, payload);
	conn_.queued();
}

void SessionRole::done(const Request &to)
{
	reply(to, op::kError, buildError(err::kOk, to.type));
}

void SessionRole::refuse(const Request &to, ErrorCode code)
{
	reply(to, op::kError, buildError(code, to.type));
}

void SessionRole::unanswered(const Request &to)
{
	if (to.ref == header_.ref)
		answered_ = true;
}

void SessionRole::push(std::uint32_t type, const Bytes &payload)
{
	conn_.link().push(type, payload);
	conn_.queued();
}

bool SessionRole::frameHeader(const FrameHeader &header)
{
	if (header.length > kMaxControlPayload) {
		conn_.drop("a request of " + std::to_string(header.length) + " bytes");
		return false;
	}
	header_ = header;
	payload_.clear();
	return true;
}

bool SessionRole::frameBody(const std::uint8_t *data, std::size_t size, bool last)
{
	payload_.insert(payload_.end(), data, data + size);
	if (last) {
		dispatch();
		engine_.settle();
	}
	return conn_.live();
}

void SessionRole::tick(Clock::time_point now)
{
	budget_.refill(now);
	const unsigned idle = engine_.config().idleTimeout;
	if (idle != 0 && now - conn_.lastActivity() > std::chrono::seconds(idle))
		conn_.close("idle for too long");
}

void SessionRole::gone()
{
	engine_.settle();
}

void SessionRole::dispatch()
{
	lastActive_ = engine_.now();
	budget_.take();
	Request r;
	r.ref = header_.ref;
	r.type = header_.type;
	r.payload = View(payload_);
	answered_ = false;

	switch (r.type) {
	case op::kSetIdentity:
		onIdentity(r);
		break;
	case op::kPing:
		reply(r, op::kPong, Bytes());
		break;
	case kGetServerGreeting:
		if (!engine_.config().greeting.empty() && !may(priv::kDontShowGreeting)) {
			// As a reply the original client drops it without a word.
			push(op::kServerGreeting, buildGreeting(engine_.config().greeting));
			unanswered(r);
		}
		break;
	case kExtraServerInfo: {
		const std::string system = hostSystem().substr(0, 255);
		Writer w(0x30);
		w.setU8(0x2c, static_cast<std::uint8_t>(system.size()));
		w.str(system);
		reply(r, kExtraServerInfoReply, w.take());
		break;
	}
	case kGetMyAddress: {
		const std::string text = (address() + ":" + std::to_string(port())).substr(0, 255);
		Writer w;
		w.u8(static_cast<std::uint8_t>(text.size()));
		w.str(text);
		reply(r, kYourAddress, w.take());
		break;
	}
	default:
		if (!handleChat(*this, r) && !handleFiles(*this, r) && !handleAccounts(*this, r) &&
		    !handleNews(*this, r))
			refuse(r, err::kUnimplemented);
		break;
	}
	if (!answered_)
		done(r);
}

void SessionRole::onIdentity(const Request &r)
{
	const auto record = proto::parseUserRecord(r.payload, 0);
	if (!record) {
		refuse(r, err::kInvalid);
		return;
	}
	const proto::UserRecord &in = record->first;
	if (may(priv::kUseAnyName)) {
		const std::string name = tidyName(in.name);
		if (!name.empty())
			user_.name = name;
	} else {
		user_.name = accountName();
	}
	user_.foreground = in.foreground;
	user_.background = in.background;
	if (in.icon.size() <= kIconMax && !proto::decodeIcon(View(in.icon)).empty())
		user_.icon = in.icon;
	else
		user_.icon.clear();
	if (in.dccPort != 0)
		user_.dccPort = in.dccPort;
	done(r);
	engine_.announceUser(*this);
}

// TransferRole

// The user behind a transfer, answered on the transfer's connection.
class TransferCaller final : public Session {
public:
	TransferCaller(Session &user, Conn &conn) : user_(user), conn_(conn) {}

	bool answered() const { return answered_; }

	std::uint32_t id() const override { return user_.id(); }
	const std::string &login() const override { return user_.login(); }
	const AccountInfo &account() const override { return user_.account(); }
	const proto::UserRecord &user() const override { return user_.user(); }
	const std::string &address() const override { return conn_.address(); }
	std::uint16_t port() const override { return conn_.port(); }
	std::int64_t connectedAt() const override { return user_.connectedAt(); }
	std::int64_t lastActive() const override { return user_.lastActive(); }
	const PrivBits &privileges() const override { return user_.privileges(); }
	void reply(const Request &to, std::uint32_t type, const Bytes &payload) override
	{
		answered_ = true;
		conn_.link().reply(to.ref, type, payload);
		conn_.queued();
	}
	void done(const Request &to) override { refuse(to, err::kOk); }
	void refuse(const Request &to, ErrorCode code) override
	{
		reply(to, op::kError, buildError(code, to.type));
	}
	void unanswered(const Request &) override { answered_ = true; }
	void push(std::uint32_t type, const Bytes &payload) override
	{
		conn_.link().push(type, payload);
		conn_.queued();
	}
	void close(const std::string &why) override { conn_.close(why); }
	Hub &hub() override { return user_.hub(); }

private:
	Session &user_;
	Conn &conn_;
	bool answered_ = false;
};

void TransferRole::startOther(const Request &r)
{
	Session *const user = engine_.session(owner_);
	const bool known = r.type == op::kGetFileList || r.type == op::kGetFileInfo ||
	                   r.type == op::kCreateFolder;
	if (!user || !known) {
		refuse(user ? err::kUnimplemented : err::kDenied,
		       "request " + std::to_string(r.type) + " on a transfer connection");
		return;
	}
	TransferCaller caller(*user, conn_);
	if (!handleFiles(caller, r) || !caller.answered())
		caller.done(r);
}

void TransferRole::refuse(ErrorCode code, const std::string &why)
{
	release();
	conn_.link().reply(header_.ref, op::kError, buildError(code, header_.type));
	conn_.queued();
	if (!why.empty())
		engine_.log(conn_.address() + ": " + why);
}

void TransferRole::fail(ErrorCode code, const std::string &why)
{
	header_.ref = uploadRef_;
	header_.type = op::kUpload;
	refuse(code, std::string());
	step_ = Step::Broken;
	conn_.close(why);
}

bool TransferRole::frameHeader(const FrameHeader &header)
{
	switch (step_) {
	case Step::Request:
		if (header.length > kMaxControlPayload) {
			conn_.drop("a request of " + std::to_string(header.length) + " bytes");
			return false;
		}
		header_ = header;
		small_.clear();
		return true;
	case Step::Receiving:
		if (header.type != op::kUploadData) {
			conn_.drop("frame " + std::to_string(header.type) + " in the middle of an upload");
			return false;
		}
		inFork_ = received_ == expected_ && dataSeen_ && forkSize_ != 0;
		if (header.length > (inFork_ ? forkSize_ : expected_ - received_)) {
			conn_.drop("more data than the upload declared");
			return false;
		}
		header_ = header;
		return true;
	default:
		conn_.drop("a frame where none belongs");
		return false;
	}
}

bool TransferRole::frameBody(const std::uint8_t *data, std::size_t size, bool last)
{
	if (step_ == Step::Request) {
		small_.insert(small_.end(), data, data + size);
		if (!last)
			return true;
		// With no bytes to send, the end of an upload comes twice.
		if (header_.type == op::kUploadData && header_.length == 0)
			return true;
		budget_.take();
		Request r;
		r.ref = header_.ref;
		r.type = header_.type;
		r.payload = View(small_);
		if (r.type == op::kDownload)
			startDownload(r);
		else if (r.type == op::kUpload)
			startUpload(r);
		else
			startOther(r);
		return conn_.live();
	}
	if (step_ != Step::Receiving)
		return false;
	// A resource fork has no place here. Its frame ends the upload, as an
	// empty one does.
	if (inFork_) {
		if (last)
			endUpload();
		return conn_.live();
	}
	if (header_.length == 0) {
		if (received_ == expected_ && forkSize_ != 0)
			dataSeen_ = true;
		else
			endUpload();
		return conn_.live();
	}
	if (!writeFile(data, size))
		return false;
	received_ += size;
	dataSeen_ = true;
	return true;
}

void TransferRole::startDownload(const Request &r)
{
	Session *const user = engine_.session(owner_);
	if (!user || !user->may(priv::kDownload)) {
		refuse(err::kDenied, "a download that is not allowed");
		return;
	}
	const auto request = files::parseDownloadRequest(r.payload);
	if (!request) {
		refuse(err::kInvalid, "a download request that cannot be read");
		return;
	}
	DownloadFile file;
	Rights rights = 0;
	ErrorCode code =
	    engine_.share().rightsOver(request->path, user->account().classId, rights);
	if (code.ok() && !(rights & right::kReadFiles))
		code = err::kDenied;
	if (code.ok())
		code = engine_.share().openDownload(request->path, file);
	if (!code.ok()) {
		refuse(code, std::string());
		return;
	}
	if (file.size > kFrameLengthMax) {
		::close(file.fd);
		refuse(err::kDenied, "a file too large for one frame");
		return;
	}
	const std::uint64_t offset =
	    std::min(request->offset - request->offset % proto::kResumeUnit, file.size);
	if (::lseek(file.fd, static_cast<off_t>(offset), SEEK_SET) == -1) {
		::close(file.fd);
		refuse(err::kDenied, std::string());
		return;
	}
	what_ = logSafe(user->login()) + " (id " + std::to_string(owner_) + ") downloads " +
	        logSafe(file.name);
	engine_.log(what_ + ", " + std::to_string(file.size) + " bytes" +
	            (offset ? " from " + std::to_string(offset) : ""));
	conn_.link().reply(r.ref, op::kDownloadReply, files::buildDownloadReply(file));
	conn_.link().beginReply(r.ref, op::kDownloadData, file.size - offset);
	file_ = file.fd;
	left_ = file.size - offset;
	plain_ = request->plainBody;
	step_ = Step::Sending;
	pump();
}

void TransferRole::pump()
{
	if (step_ != Step::Sending)
		return;
	std::uint8_t chunk[kFileChunk];
	while (left_ > 0 && conn_.link().outputSize() < kSendAhead) {
		const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(left_, sizeof chunk));
		ssize_t n;
		do
			n = read(file_, chunk, want);
		while (n == -1 && errno == EINTR);
		if (n <= 0) {
			conn_.drop(what_ + ": the file ended early");
			return;
		}
		left_ -= static_cast<std::uint64_t>(n);
		if (plain_)
			conn_.link().addPlainBody(chunk, static_cast<std::size_t>(n), left_ == 0);
		else
			conn_.link().addBody(chunk, static_cast<std::size_t>(n));
	}
	if (left_ != 0)
		return;
	::close(file_);
	file_ = -1;
	// The original server ends a download with an empty frame of its own.
	conn_.link().push(op::kDownloadData, Bytes());
	step_ = Step::Request;
}

void TransferRole::startUpload(const Request &r)
{
	Session *const user = engine_.session(owner_);
	if (!user || !user->may(priv::kUpload)) {
		refuse(err::kDenied, "an upload that is not allowed");
		return;
	}
	const auto request = files::parseUploadRequest(r.payload);
	if (!request) {
		refuse(err::kInvalid, "an upload request that cannot be read");
		return;
	}
	if (request->size > kFrameLengthMax) {
		refuse(err::kDenied, "a file too large for one frame");
		return;
	}
	Rights rights = 0;
	ErrorCode code = engine_.share().rightsIn(request->folder, user->account().classId, rights);
	if (code.ok() && !(rights & right::kCreateFiles))
		code = err::kDenied;
	if (code.ok())
		code = engine_.share().beginUpload(request->folder, request->name, request->size, upload_);
	if (!code.ok()) {
		refuse(code, std::string());
		return;
	}
	uploading_ = true;
	if (upload_.held > request->size) {
		refuse(err::kDenied, "an upload that is already larger than declared");
		return;
	}
	what_ = logSafe(user->login()) + " (id " + std::to_string(owner_) + ") uploads " +
	        logSafe(request->name);
	engine_.log(what_ + ", " + std::to_string(request->size) + " bytes, " +
	            std::to_string(upload_.held) + " held");
	expected_ = request->size - upload_.held;
	received_ = 0;
	forkSize_ = request->forkSize;
	dataSeen_ = false;
	uploadRef_ = r.ref;
	modified_ = request->modified ? kdxToUnixSeconds(request->modified) : 0;
	step_ = Step::Receiving;
	conn_.link().reply(r.ref, op::kUploadReady, files::buildUploadReady(upload_.held));
}

bool TransferRole::writeFile(const std::uint8_t *data, std::size_t size)
{
	while (size != 0) {
		const ssize_t n = write(upload_.fd, data, size);
		if (n > 0) {
			data += n;
			size -= static_cast<std::size_t>(n);
			continue;
		}
		if (n == -1 && errno == EINTR)
			continue;
		fail(err::kDenied, what_ + ": " + std::strerror(errno));
		return false;
	}
	return true;
}

void TransferRole::endUpload()
{
	if (received_ != expected_) {
		fail(err::kInvalid,
		     what_ + ": ended " + std::to_string(expected_ - received_) + " bytes short");
		return;
	}
	::close(upload_.fd);
	upload_.fd = -1;
	uploading_ = false;
	const ErrorCode code = engine_.share().finishUpload(upload_, modified_);
	if (!code.ok()) {
		fail(code, what_ + ": could not be put in place");
		return;
	}
	engine_.log(what_ + ": done");
	conn_.link().push(op::kUploadDone, Bytes());
	step_ = Step::Request;
}

void TransferRole::tick(Clock::time_point now)
{
	budget_.refill(now);
	if (now - conn_.lastActivity() <= kStallTime)
		return;
	if (step_ == Step::Request)
		conn_.close(what_.empty() ? "a transfer that never began" : std::string());
	else
		conn_.drop(what_ + ": stalled");
}

void TransferRole::release()
{
	if (file_ != -1) {
		::close(file_);
		file_ = -1;
	}
	if (uploading_) {
		if (upload_.fd != -1)
			::close(upload_.fd);
		upload_.fd = -1;
		engine_.share().abandonUpload(upload_);
		uploading_ = false;
	}
}

// Engine

Engine::~Engine()
{
	conns_.clear();
	if (listen_ != -1)
		::close(listen_);
}

bool Engine::start(std::string &error)
{
	if (config_.shareRoot.empty() || config_.dataDir.empty()) {
		error = "a server needs a folder to share and a folder for its own files";
		return false;
	}
	if (mkdir(config_.dataDir.c_str(), 0700) != 0 && errno != EEXIST) {
		error = config_.dataDir + ": " + std::strerror(errno);
		return false;
	}
	accounts_ = std::make_unique<Accounts>(config_.dataDir + "/accounts");
	share_ = std::make_unique<Share>(config_.shareRoot, config_.followOutsideLinks);
	news_ = std::make_unique<NewsStore>(config_.dataDir + "/news");
	chats_ = std::make_unique<Chats>();
	if (!accounts_->load(error) || !share_->open(error) || !news_->load(error))
		return false;

	addrinfo hints{};
	hints.ai_family = config_.bindAddress.empty() ? AF_INET : AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE | AI_NUMERICHOST;
	addrinfo *list = nullptr;
	const std::string service = std::to_string(config_.port);
	const int rc = getaddrinfo(config_.bindAddress.empty() ? nullptr : config_.bindAddress.c_str(),
	                           service.c_str(), &hints, &list);
	if (rc != 0 || !list) {
		error = "cannot listen on " + config_.bindAddress + ": " + gai_strerror(rc);
		return false;
	}
	listen_ = socket(list->ai_family, SOCK_STREAM, 0);
	int on = 1;
	bool ok = listen_ != -1;
	if (ok) {
		setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
		ok = bind(listen_, list->ai_addr, list->ai_addrlen) == 0 && listen(listen_, 64) == 0;
	}
	if (!ok)
		error = "cannot listen on port " + service + ": " + std::strerror(errno);
	freeaddrinfo(list);
	if (!ok)
		return false;
	prepare(listen_);

	sockaddr_storage bound{};
	socklen_t len = sizeof bound;
	port_ = config_.port;
	if (getsockname(listen_, reinterpret_cast<sockaddr *>(&bound), &len) == 0) {
		if (bound.ss_family == AF_INET)
			port_ = ntohs(reinterpret_cast<const sockaddr_in *>(&bound)->sin_port);
		else if (bound.ss_family == AF_INET6)
			port_ = ntohs(reinterpret_cast<const sockaddr_in6 *>(&bound)->sin6_port);
	}
	buffer_.resize(kTransferRead);
	return true;
}

void Engine::run()
{
	if (listen_ == -1)
		return;
	log("listening on port " + std::to_string(port_));
	std::vector<pollfd> fds;
	while (!stopping_.load()) {
		fds.clear();
		fds.push_back({wake_.readFd(), POLLIN, 0});
		fds.push_back({listen_, static_cast<short>(Clock::now() < acceptAfter_ ? 0 : POLLIN), 0});
		const std::size_t count = conns_.size();
		for (std::size_t i = 0; i < count; i++) {
			const Conn &c = *conns_[i];
			short events = 0;
			if (c.wantsRead())
				events |= POLLIN;
			if (c.wantsWrite())
				events |= POLLOUT;
			fds.push_back({c.fd(), events, 0});
		}
		const int rc = poll(fds.data(), static_cast<nfds_t>(fds.size()), 1000);
		if (rc == -1 && errno != EINTR) {
			log(std::string("poll: ") + std::strerror(errno));
			break;
		}
		if (rc > 0) {
			if (fds[0].revents != 0)
				wake_.drain();
			for (std::size_t i = 0; i < count; i++) {
				const short got = fds[i + 2].revents;
				if (got & (POLLIN | POLLHUP | POLLERR))
					conns_[i]->onReadable(buffer_);
				else if (got & POLLNVAL)
					conns_[i]->drop("its socket is gone");
			}
			if (fds[1].revents & POLLIN)
				acceptCallers();
		}
		const Clock::time_point now = Clock::now();
		if (now - lastTick_ >= kTick) {
			lastTick_ = now;
			tick();
		}
		sweep();
		for (const auto &c : conns_)
			if (c->wantsWrite() || c->role() || c->phase() == Conn::Phase::Closing)
				c->flush();
		sweep();
	}
	for (const auto &c : conns_)
		c->drop("the server is stopping");
	sweep();
	log("stopped");
}

void Engine::acceptCallers()
{
	for (int i = 0; i < 16; i++) {
		sockaddr_storage peer{};
		socklen_t len = sizeof peer;
		const int fd = accept(listen_, reinterpret_cast<sockaddr *>(&peer), &len);
		if (fd == -1) {
			if (errno == EMFILE || errno == ENFILE || errno == ENOBUFS || errno == ENOMEM) {
				log(std::string("cannot take a caller: ") + std::strerror(errno));
				acceptAfter_ = Clock::now() + kTick;
			}
			return;
		}
		char text[INET6_ADDRSTRLEN] = "";
		std::uint16_t port = 0;
		if (peer.ss_family == AF_INET) {
			const auto *a = reinterpret_cast<const sockaddr_in *>(&peer);
			inet_ntop(AF_INET, &a->sin_addr, text, sizeof text);
			port = ntohs(a->sin_port);
		} else if (peer.ss_family == AF_INET6) {
			const auto *a = reinterpret_cast<const sockaddr_in6 *>(&peer);
			inet_ntop(AF_INET6, &a->sin6_addr, text, sizeof text);
			port = ntohs(a->sin6_port);
		}
		const std::string address = text;
		const auto same = std::count_if(conns_.begin(), conns_.end(), [&](const auto &c) {
			return c->address() == address;
		});
		if (banned(address) || conns_.size() >= config_.maxConnections ||
		    static_cast<unsigned>(same) >= config_.maxPerAddress) {
			::close(fd);
			continue;
		}
		prepare(fd);
		int on = 1;
#ifdef SO_NOSIGPIPE
		setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
		setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
		setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
		conns_.push_back(std::make_unique<Conn>(*this, fd, address, port));
	}
}

// The original client names no account when it is given none.
const Account *Engine::accountOf(const hs::Opener &opener) const
{
	return accounts_->find(opener.login.empty() ? acct::kGuestLogin : opener.login);
}

std::optional<MasterKey> Engine::keyFor(const hs::Opener &opener)
{
	if (opener.userId != 0) {
		SessionRole *const owner = find(opener.userId);
		if (!owner || transfersOf(opener.userId) >= config_.maxTransfersPerUser)
			return std::nullopt;
		return owner->transferKey();
	}
	refreshAccounts();
	const Account *const account = accountOf(opener);
	if (!account || !has(accounts_->effective(*account), priv::kLogin))
		return std::nullopt;
	return account->key;
}

unsigned Engine::transfersOf(std::uint32_t owner) const
{
	unsigned n = 0;
	for (const auto &c : conns_)
		if (const auto *t = dynamic_cast<const TransferRole *>(c->role()))
			if (t->owner() == owner && c->live())
				n++;
	return n;
}

// The caller has proved itself: it becomes a login or a transfer.
void Engine::admit(Conn &conn)
{
	const hs::Opener &opener = conn.link().opener();
	if (opener.userId != 0) {
		if (!find(opener.userId)) {
			conn.drop("a transfer for a user who has left");
			return;
		}
		conn.setRole(std::make_unique<TransferRole>(*this, conn, opener.userId));
		return;
	}
	const Account *const account = accountOf(opener);
	if (!account) {
		conn.drop("its account went away during the login");
		return;
	}
	auto role = std::make_unique<SessionRole>(*this, conn, nextUserId_++, *account);
	SessionRole &s = *role;
	conn.setRole(std::move(role));
	roster_[s.id()] = &s;

	Bytes list;
	for (const auto &entry : roster_) {
		const Bytes record = buildUserRecord(entry.second->user());
		list.insert(list.end(), record.begin(), record.end());
	}
	s.push(op::kUserList, list);
	s.push(op::kServerInfo, buildServerInfo(s.transferKey(), s.id(), config_));
	if (!config_.greeting.empty() && !s.may(priv::kDontShowGreeting))
		s.push(op::kServerGreeting, buildGreeting(config_.greeting));
	broadcast(op::kUserJoined, buildUserRecord(s.user()), &s);
	log(conn.address() + " logged in as " + logSafe(s.login()) + " (id " + std::to_string(s.id()) +
	    ")");
	chats_->userJoined(s);
	std::string error;
	if (!accounts_->noteLogin(s.login(), unixSecondsToKdx(now()), error))
		log(error);
}

SessionRole *Engine::find(std::uint32_t id)
{
	const auto it = roster_.find(id);
	return it == roster_.end() || it->second->leaving() ? nullptr : it->second;
}

std::vector<Session *> Engine::sessions()
{
	std::vector<Session *> out;
	for (const auto &entry : roster_)
		if (!entry.second->leaving())
			out.push_back(entry.second);
	return out;
}

void Engine::broadcast(std::uint32_t type, const Bytes &payload, const Session *except)
{
	for (const auto &entry : roster_)
		if (entry.second != except && !entry.second->leaving())
			entry.second->push(type, payload);
}

void Engine::accountsChanged()
{
	for (const auto &entry : roster_) {
		SessionRole &s = *entry.second;
		if (s.leaving())
			continue;
		const Account *const account = accounts_->find(s.login());
		if (account)
			s.adopt(*account);
		if (!account || !s.may(priv::kLogin))
			s.close("its account is gone");
	}
	accountsSeen_ = accounts_->generation();
}

// Bans live until the server stops. When there are too many the one that would
// end first goes.
bool Engine::ban(const std::string &address, std::uint32_t seconds)
{
	if (address == "127.0.0.1" || address == "::1" || address == "::ffff:127.0.0.1")
		return false;
	if (bans_.size() >= kMaxBans && bans_.find(address) == bans_.end())
		bans_.erase(std::min_element(
		    bans_.begin(), bans_.end(),
		    [](const auto &a, const auto &b) { return a.second < b.second; }));
	bans_[address] = Clock::now() + std::chrono::seconds(seconds);
	return true;
}

bool Engine::banned(const std::string &address) const
{
	const auto it = bans_.find(address);
	return it != bans_.end() && Clock::now() < it->second;
}

// The accounts file may be changed by the operator while the server runs.
void Engine::refreshAccounts()
{
	std::string error;
	const Accounts::Refresh found = accounts_->refresh(error);
	if (found == Accounts::Refresh::Failed) {
		if (error != accountsProblem_)
			log(error + "; the accounts stay as they were");
		accountsProblem_ = error;
		return;
	}
	accountsProblem_.clear();
	if (accounts_->generation() != accountsSeen_) {
		log("the accounts file has changed and was read again");
		accountsChanged();
	}
}

void Engine::announceUser(Session &session)
{
	broadcast(op::kUserChanged, buildUserRecord(session.user()), nullptr);
}

void Engine::logout(SessionRole &s)
{
	s.setLoggedOut();
	roster_.erase(s.id());
	chats_->userLeft(s);
	broadcast(op::kUserDeparted, buildDeparted(s.id()), nullptr);
	// Whom the server itself puts out, it stops serving altogether.
	if (s.conn().phase() == Conn::Phase::Closing)
		for (const auto &c : conns_)
			if (const auto *t = dynamic_cast<const TransferRole *>(c->role()))
				if (t->owner() == s.id())
					c->drop("its user was disconnected");
	const std::string &why = s.conn().reason();
	log(logSafe(s.user().name) + " (id " + std::to_string(s.id()) + ") left" +
	    (why.empty() ? std::string() : ": " + why));
}

void Engine::settle()
{
	// A logout tells the others, which can end a connection in turn.
	for (bool again = true; again;) {
		again = false;
		for (const auto &entry : roster_) {
			if (entry.second->leaving() && !entry.second->loggedOut()) {
				logout(*entry.second);
				again = true;
				break;
			}
		}
	}
}

void Engine::tick()
{
	const Clock::time_point now = Clock::now();
	refreshAccounts();
	for (auto it = bans_.begin(); it != bans_.end();)
		it = it->second <= now ? bans_.erase(it) : std::next(it);
	for (const auto &c : conns_)
		c->tick(now);
}

void Engine::sweep()
{
	settle();
	for (std::size_t i = 0; i < conns_.size();) {
		Conn &c = *conns_[i];
		if (c.phase() != Conn::Phase::Dead) {
			i++;
			continue;
		}
		if (c.role())
			c.role()->gone();
		if (!c.reason().empty() && !dynamic_cast<SessionRole *>(c.role()))
			log(c.address() + (c.role() ? ": " : " turned away: ") + logSafe(c.reason(), 200));
		conns_.erase(conns_.begin() + static_cast<std::ptrdiff_t>(i));
	}
}

} // namespace
} // namespace srv

std::unique_ptr<Server> makeServer(const ServerConfig &config,
                                   std::function<void(const std::string &)> log)
{
	return std::make_unique<srv::Engine>(config, std::move(log));
}

} // namespace kdx
