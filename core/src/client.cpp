#include <kdx/client.hpp>
#include <kdx/event_queue.hpp>

#include "channel.hpp"
#include "files.hpp"
#include "messages.hpp"
#include "news.hpp"
#include "tracker.hpp"
#include "transfer.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

#include <sys/select.h>

namespace kdx {
namespace {

namespace op = proto::op;

constexpr std::uint32_t kFrameMax = 64u << 20;
constexpr std::size_t kPendingSoftMax = 256;
constexpr std::size_t kPendingHardMax = 16384;
constexpr auto kLoginTimeout = std::chrono::seconds(30);
constexpr auto kInfoTimeout = std::chrono::seconds(30);
constexpr auto kLineKeep = std::chrono::seconds(30);
// The original server blocks an address for the 31st connection in 300 s.
constexpr std::size_t kLinesMax = 25;
constexpr auto kLinesTime = std::chrono::seconds(300);
constexpr auto kRelistTime = std::chrono::seconds(30);
constexpr auto kKeepAlive = std::chrono::seconds(120);
constexpr auto kBusyTick = std::chrono::milliseconds(200);

// Text for a front end: the newline is the only line ending.
std::string lines(std::string text)
{
	std::size_t out = 0;
	for (std::size_t i = 0; i < text.size(); i++) {
		if (text[i] == '\r') {
			if (i + 1 < text.size() && text[i + 1] == '\n')
				continue;
			text[out++] = '\n';
		} else {
			text[out++] = text[i];
		}
	}
	text.resize(out);
	return text;
}

struct Lookup {
	std::mutex mutex;
	bool done = false;
	std::vector<Address> addresses;
	std::string error;
};

// What a request we sent was about, kept until the server answers it.
struct Pending {
	enum class Kind {
		Quiet,
		ListDir,
		NewsGroups,
		NewsList,
		NewsRead,
		FolderChange,
		Info,
		TrackerGroups,
		TrackerServers,
		Action,
	};
	Kind kind = Kind::Quiet;
	std::string action;
	Path path;        // ListDir: the folder; FolderChange: a folder to list again; Info: the item
	Path second;      // FolderChange: another one, if any
	bool twoFolders = false;
	std::uint32_t group = 0;
};

class RealClient final : public Client, private FrameSink {
public:
	RealClient() : wake_(std::make_shared<WakePipe>()), thread_([this] { run(); }) {}

	~RealClient() override
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			stop_ = true;
		}
		wake_->signal();
		thread_.join();
	}

	void connect(const ConnectOptions &options) override
	{
		post([this, options] { doConnect(options); });
	}

	void disconnect() override
	{
		post([this] { drop(std::string()); });
	}

	void sendChat(const std::string &text) override
	{
		post([this, text] { request(op::kSendChatText, proto::buildChatText(proto::kPublicChat, text), "chat"); });
	}

	void sendPrivateMessage(std::uint32_t userId, const std::string &text) override
	{
		post([this, userId, text] {
			request(op::kSendPrivateMessage, proto::buildPrivateMessage(userId, text), "private message");
		});
	}

	void listDir(const Path &folder) override
	{
		post([this, folder] { doListDir(folder); });
	}

	void createFolder(const Path &parent, const std::string &name) override
	{
		post([this, parent, name] {
			folderChange(op::kCreateFolder, proto::buildCreateFolder(parent, name), "create folder",
			             parent);
		});
	}

	void rename(const Path &item, const std::string &newName) override
	{
		post([this, item, newName] {
			Path parent = item;
			if (!parent.empty())
				parent.pop_back();
			folderChange(op::kSetFileInfo, proto::buildRename(item, newName), "rename", parent);
		});
	}

	void moveToTrash(const Path &parent, const std::vector<std::string> &names) override
	{
		post([this, parent, names] {
			folderChange(op::kMoveToTrash, proto::buildMoveToTrash(parent, names), "delete", parent);
		});
	}

	void move(const Path &parent, const std::vector<std::string> &names,
	          const Path &destination) override
	{
		post([this, parent, names, destination] {
			folderChange(op::kMove, proto::buildMove(destination, parent, names), "move", parent,
			             &destination);
		});
	}

	void alias(const Path &parent, const std::vector<std::string> &names,
	           const Path &destination) override
	{
		post([this, parent, names, destination] {
			folderChange(op::kCreateAlias, proto::buildMove(destination, parent, names), "alias",
			             destination);
		});
	}

	void getInfo(const Path &item) override
	{
		post([this, item] {
			Pending p;
			p.kind = Pending::Kind::Info;
			p.action = "get info";
			p.path = item;
			// The volume is asked about with no payload at all.
			const auto payload = item.empty() ? std::optional<Bytes>(Bytes()) : proto::buildPath(item);
			if (!payload) {
				refuse(p, "the name is too long for the protocol");
				return;
			}
			request(op::kGetFileInfo, *payload, std::move(p));
		});
	}

	std::uint32_t download(const Path &file, const std::string &localFile) override
	{
		return addTransfer({++nextTransferId_, false, file, localFile});
	}

	std::uint32_t upload(const std::string &localFile, const Path &folder) override
	{
		return addTransfer({++nextTransferId_, true, folder, localFile});
	}

	void cancelTransfer(std::uint32_t id) override
	{
		post([this, id] {
			for (auto &t : transfers_)
				if (t->id() == id)
					t->cancel();
		});
	}

	void listNewsGroups() override
	{
		post([this] {
			Pending p;
			p.kind = Pending::Kind::NewsGroups;
			p.action = "list news groups";
			request(op::kGetNewsgroupList, Bytes(), std::move(p));
		});
	}

	void listNews(std::uint32_t groupId) override
	{
		post([this, groupId] {
			Pending p;
			p.kind = Pending::Kind::NewsList;
			p.action = "list news";
			p.group = groupId;
			request(op::kGetNewsMessages, proto::buildGetNewsMessages(groupId), std::move(p));
		});
	}

	void readNews(std::uint32_t groupId, std::uint32_t id) override
	{
		post([this, groupId, id] {
			const auto it = bodies_.find({groupId, id});
			if (it != bodies_.end()) {
				events_.push(NewsBody{groupId, id, it->second});
				return;
			}
			Pending p;
			p.kind = Pending::Kind::NewsRead;
			p.action = "read news";
			p.group = groupId;
			request(op::kGetNewsMessage, proto::buildGetNewsMessage(groupId, id), std::move(p));
		});
	}

	void postNews(std::uint32_t groupId, const std::string &title,
	              const std::string &text) override
	{
		post([this, groupId, title, text] {
			request(op::kPostNewsMessage, proto::buildPostNews(groupId, title, text), "post news");
		});
	}

	void listTrackerGroups() override
	{
		post([this] {
			Pending p;
			p.kind = Pending::Kind::TrackerGroups;
			p.action = "list tracker groups";
			request(proto::op::kGetTrackerGroups, Bytes(), std::move(p));
		});
	}

	void listTrackerServers(const std::string &group) override
	{
		post([this, group] {
			Pending p;
			p.kind = Pending::Kind::TrackerServers;
			p.action = group;
			request(proto::op::kGetTrackerServers, proto::buildGetTrackerServers(group),
			        std::move(p));
		});
	}

	int notifyFd() const override { return events_.notifyFd(); }
	bool poll(Event &out) override { return events_.poll(out); }

private:
	// Any thread.

	void post(std::function<void()> task)
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			tasks_.push_back(std::move(task));
		}
		wake_->signal();
	}

	std::uint32_t addTransfer(const Transfer::Request &request)
	{
		post([this, request] {
			transfers_.push_back(std::make_unique<Transfer>(request, events_));
		});
		return request.id;
	}

	// The network thread from here on.

	void run()
	{
		for (;;) {
			std::deque<std::function<void()>> tasks;
			{
				std::lock_guard<std::mutex> lock(mutex_);
				if (stop_)
					break;
				tasks.swap(tasks_);
			}
			for (auto &task : tasks)
				task();
			checkLookup();
			afterControlIo();
			runTransfers();
			waitAndServe();
			tick();
		}
		transfers_.clear();
		lines_.clear();
		control_.reset();
	}

	void waitAndServe()
	{
		fd_set readable, writable;
		FD_ZERO(&readable);
		FD_ZERO(&writable);
		int top = wake_->readFd();
		FD_SET(wake_->readFd(), &readable);
		bool busy = lookup_ != nullptr;
		const auto watch = [&](int fd, bool write) {
			if (fd < 0)
				return;
			FD_SET(fd, &readable);
			if (write)
				FD_SET(fd, &writable);
			top = std::max(top, fd);
		};
		if (control_) {
			watch(control_->fd(), control_->wantsWrite());
			busy = busy || control_->status() != Channel::Status::Open;
		}
		for (auto &t : transfers_) {
			watch(t->fd(), t->wantsWrite());
			busy = true;
		}
		for (auto &l : lines_) {
			watch(l.channel->fd(), false);
			busy = true;
		}

		const auto wait = busy ? std::chrono::duration_cast<std::chrono::milliseconds>(kBusyTick)
		                       : std::chrono::duration_cast<std::chrono::milliseconds>(kKeepAlive);
		timeval tv;
		tv.tv_sec = static_cast<long>(wait.count() / 1000);
		tv.tv_usec = static_cast<int>(wait.count() % 1000) * 1000;
		const int n = select(top + 1, &readable, &writable, nullptr, &tv);
		if (n <= 0)
			return;

		if (FD_ISSET(wake_->readFd(), &readable))
			wake_->drain();
		// Between two transfers the server has nothing to say but goodbye.
		lines_.erase(std::remove_if(lines_.begin(), lines_.end(), [&](const Line &l) {
			return FD_ISSET(l.channel->fd(), &readable) != 0;
		}), lines_.end());
		if (control_ && control_->fd() >= 0) {
			const int fd = control_->fd();
			if (FD_ISSET(fd, &writable))
				control_->onWritable();
			if (control_->fd() == fd && FD_ISSET(fd, &readable))
				control_->onReadable(*this);
			afterControlIo();
		}
		for (auto &t : transfers_) {
			const int fd = t->fd();
			if (fd < 0)
				continue;
			if (FD_ISSET(fd, &writable))
				t->onWritable();
			if (t->fd() == fd && FD_ISSET(fd, &readable))
				t->onReadable();
		}
	}

	void tick()
	{
		const Clock::time_point now = Clock::now();
		if (control_) {
			control_->onTick(now);
			const auto quiet = now - control_->lastActivity();
			if (control_->status() != Channel::Status::Open && quiet > kLoginTimeout)
				drop("the server did not answer");
			else if (loggedIn_ && !options_.tracker && now - lastSent_ >= kKeepAlive)
				request(op::kPing, Bytes(), Pending());
		}
		for (auto &t : transfers_) {
			t->onTick(now);
			if (!haveInfo_ && now - t->created() > kInfoTimeout)
				t->fail("the server did not say how to open a transfer");
		}
		lines_.erase(std::remove_if(lines_.begin(), lines_.end(), [&](const Line &l) {
			return now - l.since > kLineKeep;
		}), lines_.end());
		runTransfers();
	}

	// One queue for downloads and one for uploads, like the original client,
	// each over one connection for as long as the server keeps it. Servers
	// limit the connections of an address, in number and in rate, and the
	// downloads of a user.
	void runTransfers()
	{
		bool again;
		do {
			sweepTransfers();
			const bool down = startTransfer(false), up = startTransfer(true);
			again = down || up;
		} while (again);
		relist();
	}

	// What was sent is visible in its folder now. The original server counts
	// requests, so a folder is not listed again for each of many files.
	void relist()
	{
		const Clock::time_point now = Clock::now();
		for (auto it = stale_.begin(); it != stale_.end();) {
			const bool more = std::any_of(transfers_.begin(), transfers_.end(), [&](const auto &t) {
				return t->request().upload && t->request().remote == it->first;
			});
			if (more && now < it->second) {
				++it;
				continue;
			}
			const Path folder = it->first;
			it = stale_.erase(it);
			doListDir(folder);
		}
	}

	void sweepTransfers()
	{
		for (auto it = transfers_.begin(); it != transfers_.end();) {
			if (!(*it)->finished()) {
				++it;
				continue;
			}
			const Transfer::Request &done = (*it)->request();
			if (done.upload && (*it)->succeeded() && loggedIn_)
				stale_.emplace(done.remote, Clock::now() + kRelistTime);
			if (auto channel = (*it)->takeChannel())
				lines_.push_back({std::move(channel), Clock::now()});
			it = transfers_.erase(it);
		}
	}

	void doConnect(const ConnectOptions &options)
	{
		if (control_ || lookup_)
			drop(std::string());
		if (options.host != options_.host || options.port != options_.port)
			opened_.clear();
		options_ = options;
		auto lookup = std::make_shared<Lookup>();
		lookup_ = lookup;
		std::thread([lookup, wake = wake_, host = options.host, port = options.port] {
			std::string error;
			std::vector<Address> found = resolveHost(host, port, error);
			{
				std::lock_guard<std::mutex> lock(lookup->mutex);
				lookup->addresses = std::move(found);
				lookup->error = std::move(error);
				lookup->done = true;
			}
			wake->signal();
		}).detach();
	}

	void checkLookup()
	{
		if (!lookup_)
			return;
		std::vector<Address> addresses;
		std::string error;
		{
			std::lock_guard<std::mutex> lock(lookup_->mutex);
			if (!lookup_->done)
				return;
			addresses = std::move(lookup_->addresses);
			error = std::move(lookup_->error);
		}
		lookup_.reset();
		if (addresses.empty()) {
			events_.push(Disconnected{"cannot find " + options_.host + ": " + error});
			return;
		}
		hs::OpenerSpec spec;
		spec.login = options_.login;
		spec.bare = options_.tracker;
		control_ = std::make_unique<Channel>(
		    std::move(addresses), options_.tracker ? kGuestKey : masterKey(options_.password), spec);
	}

	// Ends the session, if there is one, and says why.
	void drop(std::string reason)
	{
		const bool had = control_ || lookup_;
		lookup_.reset();
		control_.reset();
		lines_.clear();
		stale_.clear();
		pending_.clear();
		bodies_.clear();
		payload_.clear();
		for (auto &t : transfers_) {
			if (reason.empty())
				t->cancel();
			else
				t->fail("the connection to the server was lost");
		}
		transfers_.clear();
		haveInfo_ = false;
		if (loggedIn_ || !users_.empty()) {
			users_.clear();
			events_.push(UserListChanged{});
		}
		loggedIn_ = false;
		if (had)
			events_.push(Disconnected{reason});
	}

	// Looks at the control connection after anything that may have changed it.
	void afterControlIo()
	{
		if (!control_)
			return;
		if (!fatal_.empty()) {
			const std::string why = std::move(fatal_);
			fatal_.clear();
			drop(why);
			return;
		}
		switch (control_->status()) {
		case Channel::Status::Failed:
			if (control_->linkFailure() == Link::Failure::Refused)
				drop("the server refused the login: the name or the password is wrong");
			else
				drop(control_->error());
			return;
		case Channel::Status::Open:
			if (!loggedIn_)
				onLogin();
			return;
		case Channel::Status::Connecting:
		case Channel::Status::Handshake:
			return;
		}
	}

	void onLogin()
	{
		loggedIn_ = true;
		if (options_.tracker) {
			events_.push(Connected{options_.host});
			return;
		}
		proto::Identity identity;
		identity.name = options_.name.empty() ? options_.login : options_.name;
		request(op::kSetIdentity, proto::buildSetIdentity(identity), "set name");
		request(op::kJoinChat, proto::buildJoinChat(proto::kPublicChat), "join chat");
		events_.push(Connected{options_.host});
	}

	void request(std::uint32_t type, const Bytes &payload, const char *action)
	{
		Pending p;
		p.kind = Pending::Kind::Action;
		p.action = action;
		request(type, payload, std::move(p));
	}

	void request(std::uint32_t type, const std::optional<Bytes> &payload, const char *action)
	{
		if (payload)
			request(type, *payload, action);
		else
			events_.push(Failure{action, "the name is too long for the protocol"});
	}

	void request(std::uint32_t type, const Bytes &payload, Pending pending)
	{
		if (!loggedIn_) {
			refuse(pending, "not connected");
			return;
		}
		const std::uint32_t ref = control_->link().send(type, payload);
		lastSent_ = Clock::now();
		if (trace_)
			std::fprintf(stderr, "kdx > %u ref %08x len %zu\n", static_cast<unsigned>(type),
			             static_cast<unsigned>(ref), payload.size());
		if (pending.kind == Pending::Kind::Quiet)
			return;
		forgetStale();
		pending_[ref] = std::move(pending);
	}

	// Not every request is acknowledged by every server. An acknowledgement
	// that never came is dropped first, since nothing waits for it; a request
	// somebody waits for is given up only far later, and they are told.
	void forgetStale()
	{
		if (pending_.size() < kPendingSoftMax)
			return;
		auto stale = std::find_if(pending_.begin(), pending_.end(), [](const auto &entry) {
			return entry.second.kind == Pending::Kind::Action;
		});
		if (stale == pending_.end()) {
			if (pending_.size() < kPendingHardMax)
				return;
			stale = pending_.begin();
			refuse(stale->second, "the server did not answer");
		}
		pending_.erase(stale);
	}

	void doListDir(const Path &folder)
	{
		Pending p;
		p.kind = Pending::Kind::ListDir;
		p.action = "list folder";
		p.path = folder;
		const auto payload = proto::buildGetFileList(folder);
		if (!payload) {
			refuse(p, "the name is too long for the protocol");
			return;
		}
		request(op::kGetFileList, *payload, std::move(p));
	}

	void folderChange(std::uint32_t type, const std::optional<Bytes> &payload, const char *action,
	                  const Path &folder, const Path *second = nullptr)
	{
		Pending p;
		p.kind = Pending::Kind::FolderChange;
		p.action = action;
		p.path = folder;
		if (second) {
			p.second = *second;
			p.twoFolders = true;
		}
		if (!payload) {
			refuse(p, "the name is too long for the protocol");
			return;
		}
		request(type, *payload, std::move(p));
	}

	void refuse(const Pending &p, const std::string &why)
	{
		if (p.kind == Pending::Kind::ListDir)
			events_.push(DirListing{p.path, {}, why});
		else if (p.kind == Pending::Kind::Info)
			events_.push(FileInfo{p.path, {}, 0, why});
		else if (p.kind == Pending::Kind::TrackerGroups)
			events_.push(TrackerGroupList{{}, why});
		else if (p.kind == Pending::Kind::TrackerServers)
			events_.push(TrackerServerList{p.action, {}, why});
		else if (p.kind != Pending::Kind::Quiet)
			events_.push(Failure{p.action, why});
	}

	// The next one of a queue. Whether it is over already.
	bool startTransfer(bool upload)
	{
		const auto next = std::find_if(transfers_.begin(), transfers_.end(), [&](const auto &t) {
			return t->request().upload == upload && !t->finished();
		});
		if (next == transfers_.end())
			return false;
		if (!control_ && !lookup_) {
			(*next)->fail("not connected");
			return true;
		}
		if (!haveInfo_ || (*next)->started())
			return false;
		if (!lines_.empty()) {
			std::unique_ptr<Channel> channel = std::move(lines_.back().channel);
			lines_.pop_back();
			(*next)->start(std::move(channel), true);
		} else if (mayOpenLine()) {
			(*next)->start(openLine(), false);
		}
		return (*next)->finished();
	}

	bool mayOpenLine()
	{
		const Clock::time_point now = Clock::now();
		while (!opened_.empty() && now - opened_.front() > kLinesTime)
			opened_.pop_front();
		return opened_.size() < kLinesMax;
	}

	std::unique_ptr<Channel> openLine()
	{
		opened_.push_back(Clock::now());
		std::vector<Address> addresses;
		if (transferPort_ != 0)
			addresses.push_back(withPort(control_->peer(), transferPort_));
		addresses.push_back(control_->peer());
		hs::OpenerSpec spec;
		spec.userId = userId_;
		spec.demand = hs::kDemandTransfer;
		return std::make_unique<Channel>(std::move(addresses), transferKey_, spec);
	}

	// Frames of the control connection.

	bool frameHeader(const FrameHeader &header) override
	{
		if (header.length > kFrameMax) {
			fatal_ = "the server sent a message that is too large";
			return false;
		}
		header_ = header;
		payload_.clear();
		payload_.reserve(std::min<std::size_t>(header.length, 1u << 20));
		return true;
	}

	bool frameBody(const std::uint8_t *data, std::size_t size, bool last) override
	{
		payload_.insert(payload_.end(), data, data + size);
		if (last)
			dispatch(header_, View(payload_));
		return true;
	}

	// The request a frame answers: a reply repeats the request's reference.
	// Servers also send such frames unasked, and those answer nothing.
	std::optional<Pending> takePending(const FrameHeader &header, Pending::Kind kind)
	{
		const auto it = pending_.find(header.ref);
		if (header.counter != kReplyCounter || it == pending_.end() || it->second.kind != kind)
			return std::nullopt;
		Pending p = std::move(it->second);
		pending_.erase(it);
		return p;
	}

	void dispatch(const FrameHeader &header, View payload)
	{
		if (trace_)
			std::fprintf(stderr, "kdx < %u ref %08x counter %u len %zu\n",
			             static_cast<unsigned>(header.type), static_cast<unsigned>(header.ref),
			             static_cast<unsigned>(header.counter), payload.size());
		if (traceBytes_) {
			for (std::size_t i = 0; i < payload.size() && i < 256; i++)
				std::fprintf(stderr, "%02x%s", payload.data()[i], i % 32 == 31 ? "\n" : "");
			std::fprintf(stderr, "\n");
		}
		// A server may speak in the same packet that accepts the login.
		if (!loggedIn_)
			onLogin();
		switch (header.type) {
		case op::kError:
			onError(header, payload);
			break;
		case op::kUserList:
			users_ = proto::parseUserList(payload).users;
			pushUsers();
			break;
		case op::kUserChanged:
		case op::kUserJoined:
			for (proto::UserRecord &u : proto::parseUserList(payload).users)
				putUser(std::move(u));
			pushUsers();
			break;
		case op::kUserDeparted:
			if (const auto id = proto::parseUserDeparted(payload)) {
				users_.erase(std::remove_if(users_.begin(), users_.end(),
				                            [&](const proto::UserRecord &u) { return u.id == *id; }),
				             users_.end());
				pushUsers();
			}
			break;
		case op::kServerInfo:
			if (const auto info = proto::parseServerInfo(payload)) {
				transferKey_ = info->transferKey;
				transferPort_ = info->transferPort;
				userId_ = info->userId;
				haveInfo_ = userId_ != 0;
				events_.push(ServerInfo{info->name, info->description, info->hostname, userId_});
			}
			break;
		case op::kServerGreeting:
			if (const auto text = proto::parseGreeting(payload); text && !text->empty())
				events_.push(Greeting{lines(*text)});
			break;
		case op::kRecvChatText:
			if (const auto chat = proto::parseChatText(payload); chat && chat->chatId == proto::kPublicChat)
				events_.push(
				    ChatLine{userName(chat->senderId), lines(chat->text), chat->senderId});
			break;
		case op::kPrivateMessageIn:
			if (const auto pm = proto::parsePrivateMessage(payload))
				events_.push(PrivateMessage{pm->from, userName(pm->from), lines(pm->text)});
			break;
		case op::kFileList:
			onFileList(header, payload);
			break;
		case op::kFileInfo:
			onFileInfo(header, payload);
			break;
		case op::kNewsgroupList:
			onNewsGroups(header, payload);
			break;
		case proto::op::kTrackerGroups:
			onTrackerGroups(header, payload);
			break;
		case proto::op::kTrackerServers:
			onTrackerServers(header, payload);
			break;
		case op::kNewsMessages:
			onNewsMessages(header, payload);
			break;
		case op::kNewsMessage:
			takePending(header, Pending::Kind::NewsRead);
			if (const auto m = proto::parseNewsMessage(payload))
				events_.push(NewsBody{m->groupId, m->id, lines(m->body)});
			break;
		case op::kNewsMessagePosted:
		case op::kNewsMessageDeleted:
			if (const auto notice = proto::parseNewsNotice(payload)) {
				bodies_.erase({notice->groupId, notice->messageId});
				events_.push(NewsChanged{notice->groupId, notice->count});
			}
			break;
		default:
			break;
		}
	}

	void onError(const FrameHeader &header, View payload)
	{
		const auto reply = proto::parseError(payload);
		if (!reply)
			return;
		const auto it = pending_.find(header.ref);
		if (it == pending_.end()) {
			if (!reply->ok())
				events_.push(Failure{"request " + std::to_string(reply->opcode), reply->message()});
			return;
		}
		if (!reply->ok()) {
			const Pending p = std::move(it->second);
			pending_.erase(it);
			refuse(p, reply->message());
			return;
		}
		switch (it->second.kind) {
		case Pending::Kind::ListDir:
		case Pending::Kind::Info:
		case Pending::Kind::NewsGroups:
		case Pending::Kind::NewsList:
		case Pending::Kind::NewsRead:
		case Pending::Kind::TrackerGroups:
		case Pending::Kind::TrackerServers:
			// The data is still to come.
			return;
		case Pending::Kind::FolderChange: {
			const Pending p = std::move(it->second);
			pending_.erase(it);
			doListDir(p.path);
			if (p.twoFolders && p.second != p.path)
				doListDir(p.second);
			return;
		}
		case Pending::Kind::Quiet:
		case Pending::Kind::Action:
			pending_.erase(it);
			return;
		}
	}

	void onFileList(const FrameHeader &header, View payload)
	{
		// A list sent unasked does not say which folder it is; ours follow
		// every change we make anyway.
		const auto p = takePending(header, Pending::Kind::ListDir);
		if (!p)
			return;
		const proto::FileList list = proto::parseFileList(payload);
		DirListing out;
		out.path = p->path;
		out.entries.reserve(list.items.size());
		for (const proto::FileItem &item : list.items)
			out.entries.push_back(entryOf(item));
		if (!list.clean && list.items.empty())
			out.error = "the server sent a list that cannot be read";
		events_.push(std::move(out));
	}

	static DirEntry entryOf(const proto::FileItem &item)
	{
		DirEntry e;
		e.name = item.name;
		e.isDir = item.isFolder();
		e.size = e.isDir ? 0 : item.size;
		e.modified = kdxToUnixSeconds(item.modified);
		e.type = item.typeTag;
		e.isAlias = item.isAlias();
		return e;
	}

	void onFileInfo(const FrameHeader &header, View payload)
	{
		const auto p = takePending(header, Pending::Kind::Info);
		if (!p)
			return;
		FileInfo out;
		out.path = p->path;
		if (const auto item = proto::parseFileInfo(payload)) {
			out.entry = entryOf(*item);
			out.created = kdxToUnixSeconds(item->created);
		} else {
			out.error = "the server sent an answer that cannot be read";
		}
		events_.push(std::move(out));
	}

	void onTrackerGroups(const FrameHeader &header, View payload)
	{
		if (!takePending(header, Pending::Kind::TrackerGroups))
			return;
		const auto list = proto::parseTrackerGroups(payload);
		TrackerGroupList out;
		for (const proto::TrackerGroupRecord &g : list.items)
			out.groups.push_back({g.name, g.description, g.servers});
		if (!list.clean && list.items.empty())
			out.error = "the tracker sent a list that cannot be read";
		events_.push(std::move(out));
	}

	void onTrackerServers(const FrameHeader &header, View payload)
	{
		const auto p = takePending(header, Pending::Kind::TrackerServers);
		if (!p)
			return;
		const auto list = proto::parseTrackerServers(payload);
		TrackerServerList out;
		out.group = p->action;
		for (const proto::TrackerServerRecord &s : list.items) {
			const std::uint32_t a = s.address;
			out.servers.push_back(
			    {s.name, s.description,
			     std::to_string(a >> 24) + "." + std::to_string((a >> 16) & 0xff) + "." +
			         std::to_string((a >> 8) & 0xff) + "." + std::to_string(a & 0xff),
			     s.port, s.users, kdxToUnixSeconds(s.registered)});
		}
		if (!list.clean && list.items.empty())
			out.error = "the tracker sent a list that cannot be read";
		events_.push(std::move(out));
	}

	void onNewsGroups(const FrameHeader &header, View payload)
	{
		takePending(header, Pending::Kind::NewsGroups);
		NewsGroupList out;
		for (const proto::Newsgroup &g : proto::parseNewsgroupList(payload).groups)
			out.groups.push_back({g.id, g.name, g.messages, g.description});
		events_.push(std::move(out));
	}

	void onNewsMessages(const FrameHeader &header, View payload)
	{
		const auto p = takePending(header, Pending::Kind::NewsList);
		proto::NewsMessages list = proto::parseNewsMessages(payload);
		NewsMessageList out;
		out.groupId = p ? p->group : list.groupId;
		for (auto it = bodies_.begin(); it != bodies_.end();)
			it = it->first.first == out.groupId ? bodies_.erase(it) : std::next(it);
		for (proto::NewsMessage &m : list.messages) {
			out.messages.push_back(
			    {m.id, m.title, m.from.empty() ? m.login : m.from, kdxToUnixSeconds(m.timestamp)});
			bodies_[{out.groupId, m.id}] = lines(std::move(m.body));
		}
		events_.push(std::move(out));
	}

	void putUser(proto::UserRecord user)
	{
		for (proto::UserRecord &u : users_) {
			if (u.id == user.id) {
				u = std::move(user);
				return;
			}
		}
		users_.push_back(std::move(user));
	}

	void pushUsers()
	{
		UserListChanged out;
		out.users.reserve(users_.size());
		for (const proto::UserRecord &u : users_) {
			const auto rgb = [](const proto::Rgb &c) {
				return static_cast<std::uint32_t>(c[0]) << 16 |
				       static_cast<std::uint32_t>(c[1]) << 8 | c[2];
			};
			out.users.push_back(
			    {u.id, u.name, rgb(u.foreground), rgb(u.background), proto::decodeIcon(u.icon)});
		}
		events_.push(std::move(out));
	}

	std::string userName(std::uint32_t id) const
	{
		for (const proto::UserRecord &u : users_)
			if (u.id == id)
				return u.name;
		return "user " + std::to_string(id);
	}

	EventQueue events_;
	std::shared_ptr<WakePipe> wake_;

	std::mutex mutex_;
	std::deque<std::function<void()>> tasks_;
	bool stop_ = false;
	std::atomic<std::uint32_t> nextTransferId_{0};

	// The network thread only.
	ConnectOptions options_;
	std::shared_ptr<Lookup> lookup_;
	std::unique_ptr<Channel> control_;
	bool loggedIn_ = false;
	std::string fatal_;
	Clock::time_point lastSent_{};

	FrameHeader header_;
	Bytes payload_;
	std::map<std::uint32_t, Pending> pending_;

	std::vector<proto::UserRecord> users_;
	bool haveInfo_ = false;
	MasterKey transferKey_{};
	std::uint16_t transferPort_ = 0;
	std::uint32_t userId_ = 0;
	std::map<std::pair<std::uint32_t, std::uint32_t>, std::string> bodies_;
	std::vector<std::unique_ptr<Transfer>> transfers_; // in the order they were asked for
	struct Line {
		std::unique_ptr<Channel> channel;
		Clock::time_point since;
	};
	std::vector<Line> lines_; // transfer connections between two transfers
	std::deque<Clock::time_point> opened_;
	std::map<Path, Clock::time_point> stale_; // folders to list, and by when

	// KDX_TRACE in the environment lists every frame on stderr, KDX_TRACE=2
	// with the first bytes of what the server sent.
	const bool trace_ = std::getenv("KDX_TRACE") != nullptr;
	const bool traceBytes_ = trace_ && std::string(std::getenv("KDX_TRACE")) == "2";

	std::thread thread_; // last: started after everything above exists
};

} // namespace

std::unique_ptr<Client> makeClient()
{
	return std::make_unique<RealClient>();
}

} // namespace kdx
