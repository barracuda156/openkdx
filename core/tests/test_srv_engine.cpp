// The server as a whole, with the real client talking to it over loopback.

#include "channel.hpp"
#include "check.hpp"
#include "files.hpp"
#include "messages.hpp"
#include "server/accounts.hpp"
#include "server/chat_wire.hpp"
#include "server/session.hpp"

#include <kdx/server.hpp>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstring>
#include <deque>
#include <map>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <dirent.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace kdx;
using Bytes = std::vector<std::uint8_t>;

namespace {

using SteadyClock = std::chrono::steady_clock;
constexpr auto kWait = std::chrono::seconds(5);

const char *g_section = "";

void section(const char *name)
{
	g_section = name;
	std::fprintf(stderr, "engine: %s\n", name);
}

// A client and the events it gave that nobody has taken yet.
class Probe {
public:
	Probe() : client_(makeClient()) {}
	Client *operator->() const { return client_.get(); }

	template <class T, class Pred> T next(Pred pred)
	{
		const SteadyClock::time_point deadline = SteadyClock::now() + kWait;
		for (;;) {
			for (auto it = backlog_.begin(); it != backlog_.end(); ++it) {
				T *e = std::get_if<T>(&*it);
				if (e && pred(static_cast<const T &>(*e))) {
					T out = std::move(*e);
					backlog_.erase(it);
					return out;
				}
			}
			if (!pull(deadline)) {
				std::fprintf(stderr, "%s: an event did not arrive in time\n", g_section);
				std::exit(1);
			}
		}
	}
	template <class T> T next()
	{
		return next<T>([](const T &) { return true; });
	}
	template <class T> bool has() const
	{
		return std::any_of(backlog_.begin(), backlog_.end(),
		                   [](const Event &e) { return std::holds_alternative<T>(e); });
	}
	void settle(int ms)
	{
		const SteadyClock::time_point deadline =
		    SteadyClock::now() + std::chrono::milliseconds(ms);
		while (pull(deadline))
			;
	}
	TransferProgress finished(std::uint32_t id)
	{
		return next<TransferProgress>([&](const TransferProgress &p) {
			return p.id == id && p.state != TransferState::Active;
		});
	}

private:
	bool pull(SteadyClock::time_point deadline)
	{
		if (take())
			return true;
		const auto left =
		    std::chrono::duration_cast<std::chrono::milliseconds>(deadline - SteadyClock::now());
		if (left.count() <= 0)
			return false;
		readable(client_->notifyFd(), static_cast<int>(left.count()));
		return take() || SteadyClock::now() < deadline;
	}
	bool take()
	{
		Event e;
		bool got = false;
		while (client_->poll(e)) {
			backlog_.push_back(std::move(e));
			got = true;
		}
		return got;
	}

	std::unique_ptr<Client> client_;
	std::deque<Event> backlog_;
};

// A caller that sends any request it is told to and keeps the frames it gets.
class Raw : public FrameSink {
public:
	Raw(std::uint16_t port, const hs::OpenerSpec &spec, const MasterKey &key)
	{
		std::string error;
		channel_.reset(new Channel(resolveHost("127.0.0.1", port, error), key, spec));
		CHECK(until([this] { return channel_->status() == Channel::Status::Open; }));
	}
	Raw(std::uint16_t port, const std::string &login, const std::string &password)
	    : Raw(port, loginSpec(login), masterKey(password))
	{
	}

	std::uint32_t send(std::uint32_t type, const Bytes &payload)
	{
		return channel_->link().send(type, payload);
	}
	Link &link() { return channel_->link(); }
	// Everything queued has gone to the system.
	void flush()
	{
		CHECK(until([this] { return !channel_->wantsWrite(); }));
	}
	// The next frame of this type; frames of others are thrown away.
	Bytes frame(std::uint32_t type)
	{
		return frame(type, type).second;
	}
	std::pair<std::uint32_t, Bytes> frame(std::uint32_t type, std::uint32_t orType)
	{
		std::pair<std::uint32_t, Bytes> out;
		CHECK(until([&] {
			while (!frames_.empty()) {
				out = std::move(frames_.front());
				frames_.pop_front();
				if (out.first == type || out.first == orType)
					return true;
			}
			return false;
		}));
		return out;
	}
	// Of the last frame of this type that arrived.
	int counter(std::uint32_t type) const { return counters_.at(type); }
	bool closed()
	{
		return until([this] { return channel_->status() == Channel::Status::Failed; });
	}

	bool frameHeader(const FrameHeader &header) override
	{
		type_ = header.type;
		counters_[type_] = header.counter;
		body_.clear();
		return true;
	}
	bool frameBody(const std::uint8_t *data, std::size_t size, bool last) override
	{
		body_.insert(body_.end(), data, data + size);
		if (last)
			frames_.emplace_back(type_, body_);
		return true;
	}

private:
	static hs::OpenerSpec loginSpec(const std::string &login)
	{
		hs::OpenerSpec spec;
		spec.login = login;
		return spec;
	}
	template <class Pred> bool until(Pred pred)
	{
		const SteadyClock::time_point deadline = SteadyClock::now() + kWait;
		while (!pred()) {
			if (SteadyClock::now() > deadline)
				return false;
			if (channel_->status() == Channel::Status::Failed)
				return pred();
			pollfd p{channel_->fd(), POLLIN, 0};
			if (channel_->wantsWrite())
				p.events |= POLLOUT;
			if (::poll(&p, 1, 100) > 0) {
				if (p.revents & POLLOUT)
					channel_->onWritable();
				if (p.revents & (POLLIN | POLLHUP | POLLERR))
					channel_->onReadable(*this);
			}
		}
		return true;
	}

	std::unique_ptr<Channel> channel_;
	std::uint32_t type_ = 0;
	Bytes body_;
	std::map<std::uint32_t, int> counters_;
	std::deque<std::pair<std::uint32_t, Bytes>> frames_;
};

Bytes pattern(std::size_t n, std::uint32_t seed)
{
	Bytes out(n);
	std::uint32_t x = seed * 2654435761u + 0x9e3779b9u;
	for (std::size_t i = 0; i < n; i++) {
		x = x * 1664525u + 1013904223u;
		out[i] = static_cast<std::uint8_t>(x >> 24);
	}
	return out;
}

void writeFile(const std::string &path, const Bytes &data)
{
	std::ofstream out(path, std::ios::binary);
	out.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
	CHECK(out.good());
}

Bytes readFile(const std::string &path)
{
	std::ifstream in(path, std::ios::binary);
	CHECK(in.is_open());
	return Bytes(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void removeTree(const std::string &path)
{
	struct stat st {};
	if (lstat(path.c_str(), &st) != 0)
		return;
	if (S_ISDIR(st.st_mode)) {
		if (DIR *d = opendir(path.c_str())) {
			while (const dirent *e = readdir(d)) {
				const std::string name = e->d_name;
				if (name != "." && name != "..")
					removeTree(path + "/" + name);
			}
			closedir(d);
		}
		rmdir(path.c_str());
	} else {
		unlink(path.c_str());
	}
}

struct Running {
	std::string top;
	std::unique_ptr<Server> server;
	std::thread thread;
	std::mutex mutex;
	std::vector<std::string> lines;

	explicit Running(ServerConfig config = ServerConfig())
	{
		char name[] = "/tmp/kdx-srv-engine-XXXXXX";
		CHECK(mkdtemp(name) != nullptr);
		top = name;
		CHECK(mkdir((top + "/share").c_str(), 0755) == 0);
		CHECK(mkdir((top + "/data").c_str(), 0700) == 0);
		CHECK(mkdir((top + "/local").c_str(), 0755) == 0);

		srv::Accounts accounts(top + "/data/accounts");
		std::string error;
		CHECK(accounts.load(error));
		const auto admin = accounts.classByName("Administrator");
		CHECK(admin);
		CHECK(accounts.add("admin", "The Admin", "secret", *admin, error));

		config.bindAddress = "127.0.0.1";
		config.port = 0;
		config.shareRoot = top + "/share";
		config.dataDir = top + "/data";
		if (config.greeting.empty())
			config.greeting = "Welcome.\nSecond line.";
		server = makeServer(config, [this](const std::string &line) {
			std::lock_guard<std::mutex> lock(mutex);
			lines.push_back(line);
		});
		if (!server->start(error)) {
			std::fprintf(stderr, "start: %s\n", error.c_str());
			std::exit(1);
		}
		thread = std::thread([this] { server->run(); });
	}
	~Running()
	{
		server->stop();
		thread.join();
		removeTree(top);
	}

	ConnectOptions guest(const std::string &name) const
	{
		ConnectOptions o;
		o.host = "127.0.0.1";
		o.port = server->port();
		o.name = name;
		return o;
	}
	ConnectOptions admin(const std::string &name) const
	{
		ConnectOptions o = guest(name);
		o.login = "admin";
		o.password = "secret";
		return o;
	}
};

bool hasUser(const UserListChanged &list, const std::string &name)
{
	return std::any_of(list.users.begin(), list.users.end(),
	                   [&](const User &u) { return u.name == name; });
}

void testLoginAndChat()
{
	section("login, the user list and chat");
	Running run;
	Probe a, b;
	a->connect(run.guest("Anna"));
	a.next<Connected>();
	const ServerInfo info = a.next<ServerInfo>();
	CHECK(info.name == "openkdx server");
	CHECK(info.userId != 0);
	CHECK(a.next<Greeting>().text == "Welcome.\nSecond line.");
	a.next<UserListChanged>([](const UserListChanged &l) { return hasUser(l, "Anna"); });

	b->connect(run.admin("Boris"));
	b.next<Connected>();
	const ServerInfo infoB = b.next<ServerInfo>();
	CHECK(infoB.userId != info.userId);
	b.next<UserListChanged>([](const UserListChanged &l) {
		return hasUser(l, "Anna") && hasUser(l, "Boris");
	});
	a.next<UserListChanged>([](const UserListChanged &l) { return hasUser(l, "Boris"); });

	a->sendChat("hello there");
	const ChatLine atB = b.next<ChatLine>();
	CHECK(atB.text == "hello there");
	CHECK(atB.from == "Anna");
	CHECK(a.next<ChatLine>().text == "hello there");

	b->sendPrivateMessage(info.userId, "psst");
	const PrivateMessage pm = a.next<PrivateMessage>();
	CHECK(pm.text == "psst");
	CHECK(pm.from == "Boris");

	b->disconnect();
	b.next<Disconnected>();
	a.next<UserListChanged>([](const UserListChanged &l) { return !hasUser(l, "Boris"); });

	section("a wrong password");
	Probe c;
	ConnectOptions wrong = run.admin("Carl");
	wrong.password = "not it";
	c->connect(wrong);
	CHECK(!c.next<Disconnected>().reason.empty());
	Probe d;
	ConnectOptions nobody = run.guest("Dora");
	nobody.login = "nobody";
	d->connect(nobody);
	CHECK(!d.next<Disconnected>().reason.empty());
}

void testNoLogin()
{
	section("no login at all is the guest account");
	Running run;
	hs::OpenerSpec spec;
	spec.bare = true;
	Raw e(run.server->port(), spec, kGuestKey);
	e.send(proto::op::kSetIdentity, proto::buildSetIdentity(proto::Identity()));
	const auto info = proto::parseServerInfo(e.frame(proto::op::kServerInfo));
	CHECK(info);
	const auto entry = proto::parseUserRecord(e.frame(proto::op::kUserChanged), 0);
	CHECK(entry && entry->first.name == "Guest");
}

void testFiles()
{
	section("folders and transfers");
	Running run;
	const std::string share = run.top + "/share", local = run.top + "/local";
	const std::size_t sizes[] = {0, 1, 15, 16, 17, 65536, 65537, 1000003};
	CHECK(mkdir((share + "/docs").c_str(), 0755) == 0);
	for (const std::size_t n : sizes)
		writeFile(share + "/docs/f" + std::to_string(n), pattern(n, static_cast<std::uint32_t>(n)));

	Probe a;
	a->connect(run.admin("Anna"));
	a.next<Connected>();
	a.next<ServerInfo>();

	a->listDir(Path{});
	const DirListing root = a.next<DirListing>();
	CHECK(root.error.empty());
	CHECK(root.entries.size() == 1);
	CHECK(root.entries[0].name == "docs" && root.entries[0].isDir);

	a->listDir(Path{"docs"});
	const DirListing docs = a.next<DirListing>([](const DirListing &l) { return l.path.size() == 1; });
	CHECK(docs.entries.size() == std::size(sizes));

	for (const std::size_t n : sizes) {
		const std::string name = "f" + std::to_string(n);
		const std::uint32_t id = a->download(Path{"docs", name}, local + "/" + name);
		const TransferProgress p = a.finished(id);
		if (p.state != TransferState::Done)
			std::fprintf(stderr, "download of %s: %s\n", name.c_str(), p.error.c_str());
		CHECK(p.state == TransferState::Done);
		CHECK(readFile(local + "/" + name) == pattern(n, static_cast<std::uint32_t>(n)));
	}

	a->createFolder(Path{}, "incoming");
	a.next<DirListing>([](const DirListing &l) {
		return l.path.empty() && l.entries.size() == 2;
	});
	for (const std::size_t n : sizes) {
		const std::string name = "u" + std::to_string(n);
		writeFile(local + "/" + name, pattern(n, static_cast<std::uint32_t>(n) + 7));
		const std::uint32_t id = a->upload(local + "/" + name, Path{"incoming"});
		const TransferProgress p = a.finished(id);
		if (p.state != TransferState::Done)
			std::fprintf(stderr, "upload of %s: %s\n", name.c_str(), p.error.c_str());
		CHECK(p.state == TransferState::Done);
		CHECK(readFile(share + "/incoming/" + name) == pattern(n, static_cast<std::uint32_t>(n) + 7));
	}

	a->download(Path{"docs", "missing"}, local + "/missing");
	CHECK(a.next<TransferProgress>([](const TransferProgress &p) {
		return p.state == TransferState::Failed;
	}).error != "");
}

void testNews()
{
	section("news");
	Running run;
	Probe a, b;
	a->connect(run.admin("Anna"));
	a.next<ServerInfo>();
	b->connect(run.guest("Boris"));
	b.next<ServerInfo>();

	a->listNewsGroups();
	const NewsGroupList groups = a.next<NewsGroupList>();
	CHECK(!groups.groups.empty());
	const std::uint32_t group = groups.groups[0].id;
	a->postNews(group, "A title", "The body.\nOf two lines.");
	CHECK(b.next<NewsChanged>().groupId == group);
	b->listNews(group);
	const NewsMessageList list = b.next<NewsMessageList>();
	CHECK(list.messages.size() == 1);
	CHECK(list.messages[0].title == "A title");
	CHECK(list.messages[0].from == "Anna");
	b->readNews(group, list.messages[0].id);
	CHECK(b.next<NewsBody>().text == "The body.\nOf two lines.");
}

void testFolderRules()
{
	section("guests and the tags in folder names");
	Running run;
	const std::string share = run.top + "/share", local = run.top + "/local";
	for (const char *f : {"/docs", "/Up [UL]", "/Box [DB]"})
		CHECK(mkdir((share + f).c_str(), 0755) == 0);
	writeFile(share + "/Box [DB]/secret", pattern(100, 1));
	writeFile(share + "/Up [UL]/there", pattern(100, 2));
	CHECK(symlink("Box [DB]/secret", (share + "/docs/peek").c_str()) == 0);
	writeFile(local + "/new", pattern(5000, 3));
	writeFile(local + "/there", pattern(5000, 4));

	Probe g;
	g->connect(run.guest("Gast"));
	g.next<ServerInfo>();
	const auto state = [&](std::uint32_t id) { return g.finished(id).state; };
	const Path up{"Up [UL]"}, box{"Box [DB]"}, docs{"docs"};
	CHECK(state(g->upload(local + "/new", up)) == TransferState::Done);
	CHECK(readFile(share + "/Up [UL]/new") == pattern(5000, 3));
	CHECK(state(g->upload(local + "/new", box)) == TransferState::Done);
	CHECK(readFile(share + "/Box [DB]/new") == pattern(5000, 3));
	CHECK(state(g->upload(local + "/new", docs)) == TransferState::Failed);
	CHECK(state(g->upload(local + "/new", Path{})) == TransferState::Failed);
	CHECK(state(g->upload(local + "/there", up)) == TransferState::Failed);
	CHECK(readFile(share + "/Up [UL]/there") == pattern(100, 2));

	CHECK(state(g->download(Path{"Up [UL]", "new"}, local + "/got")) == TransferState::Done);
	CHECK(state(g->download(Path{"Box [DB]", "secret"}, local + "/no1")) == TransferState::Failed);
	CHECK(state(g->download(Path{"docs", "peek"}, local + "/no2")) == TransferState::Failed);
	g->listDir(box);
	const DirListing list = g.next<DirListing>([&](const DirListing &l) { return l.path == box; });
	CHECK(list.error.empty() && list.entries.empty());
}

struct Login {
	Raw link;
	std::uint32_t userId = 0;
	MasterKey transferKey{};

	Login(const Running &run, const std::string &login, const std::string &password)
	    : link(run.server->port(), login, password)
	{
		link.send(proto::op::kSetIdentity, proto::buildSetIdentity(proto::Identity()));
		const auto info = proto::parseServerInfo(link.frame(proto::op::kServerInfo));
		CHECK(info);
		userId = static_cast<std::uint32_t>(info->userId);
		transferKey = info->transferKey;
		// The original draws a box for a carriage return.
		const Bytes greeting = link.frame(proto::op::kServerGreeting);
		CHECK(std::string(greeting.begin() + 4, greeting.end()) == "Welcome.\nSecond line.");
	}
	Raw transfer(const Running &run) const
	{
		hs::OpenerSpec spec;
		spec.userId = userId;
		spec.demand = hs::kDemandTransfer;
		return Raw(run.server->port(), spec, transferKey);
	}
};

// How much of the file the server holds; nothing if it refuses.
std::optional<std::uint64_t> offer(Raw &transfer, const std::string &name, std::size_t size,
                                   std::size_t forkSize = 0)
{
	proto::UploadRequest request;
	request.name = name;
	request.size = size;
	request.forkSize = forkSize;
	transfer.send(proto::op::kUpload, *proto::buildUploadRequest(request));
	const auto answer = transfer.frame(proto::op::kUploadReady, proto::op::kError);
	if (answer.first == proto::op::kError)
		return std::nullopt;
	return proto::parseUploadReady(answer.second);
}

void testResume()
{
	section("an upload that broke off goes on");
	Running run;
	const Bytes whole = pattern(300000, 9);
	const Login a(run, "admin", "secret");
	{
		Raw t = a.transfer(run);
		CHECK(offer(t, "part", whole.size()) == 0u);
		Raw second = a.transfer(run);
		CHECK(!offer(second, "part", whole.size())); // one writer at a time
		t.link().beginFrame(proto::op::kUploadData, whole.size());
		t.link().addBody(whole.data(), 100000);
		t.flush();
	}
	const SteadyClock::time_point deadline = SteadyClock::now() + kWait;
	std::uint64_t held = 0;
	std::unique_ptr<Raw> t;
	for (;;) {
		t.reset(new Raw(a.transfer(run)));
		if (const auto got = offer(*t, "part", whole.size())) {
			held = *got;
			break;
		}
		CHECK(SteadyClock::now() < deadline);
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	}
	CHECK(held > 0 && held <= 100000 && held % 4096 == 0);
	t->link().beginFrame(proto::op::kUploadData, whole.size() - held);
	t->link().addBody(whole.data() + held, whole.size() - held);
	t->send(proto::op::kUploadData, Bytes());
	t->frame(proto::op::kUploadDone);
	CHECK(t->counter(proto::op::kUploadDone) == 0); // as the original sends it
	CHECK(readFile(run.top + "/share/part") == whole);

	section("a download that starts further on");
	for (const std::uint64_t offset : {5000ull, 299999ull, 300000ull, 1ull << 40, ~0ull}) {
		Bytes request = *proto::buildDownloadRequest({"part"}, false);
		storeBe64(&request[0], offset);
		t->send(proto::op::kDownload, request);
		const auto reply = proto::parseDownloadReply(t->frame(proto::op::kDownloadReply));
		CHECK(reply && reply->size == whole.size());
		const std::size_t from =
		    static_cast<std::size_t>(std::min<std::uint64_t>(offset - offset % 4096, whole.size()));
		CHECK(t->frame(proto::op::kDownloadData) == Bytes(whole.begin() + from, whole.end()));
		CHECK(t->frame(proto::op::kDownloadData).empty());
		CHECK(t->counter(proto::op::kDownloadData) == 0);
	}
}

// As the original client moves a folder.
void testFolderTransfer()
{
	section("many items over one transfer connection");
	Running run;
	const Login a(run, "admin", "secret");
	Raw t = a.transfer(run);
	const auto created = [&](const std::string &name) {
		t.send(proto::op::kCreateFolder, *proto::buildCreateFolder({}, name));
		const Bytes answer = t.frame(proto::op::kError);
		CHECK(loadBe32(&answer[4]) == proto::op::kCreateFolder);
		return loadBe16(&answer[0]) == 0 && loadBe16(&answer[2]) == 0;
	};
	const auto put = [&](const std::string &name, const Bytes &data) {
		CHECK(offer(t, name, data.size()) == 0u);
		t.link().beginFrame(proto::op::kUploadData, data.size());
		t.link().addBody(data.data(), data.size());
		t.send(proto::op::kUploadData, Bytes());
		t.frame(proto::op::kUploadDone);
		CHECK(readFile(run.top + "/share/" + name) == data);
	};
	CHECK(created("one"));
	CHECK(!created("one"));
	put("first", pattern(5000, 1));
	put("empty", Bytes());
	const auto putForked = [&](const std::string &name, const Bytes &data, std::size_t sent) {
		CHECK(offer(t, name, data.size(), 100) == 0u);
		t.link().beginFrame(proto::op::kUploadData, data.size());
		t.link().addBody(data.data(), data.size());
		t.send(proto::op::kUploadData, pattern(sent, 7));
		t.frame(proto::op::kUploadDone);
		CHECK(readFile(run.top + "/share/" + name) == data);
	};
	putForked("forked", pattern(5000, 4), 100);
	putForked("forked empty", Bytes(), 100);
	putForked("fork left out", pattern(5000, 5), 0);
	putForked("fork left out empty", Bytes(), 0);
	CHECK(!offer(t, "..", 10));
	put("second", pattern(70000, 2));
	CHECK(created("two"));
	t.send(proto::op::kGetFileList, *proto::buildGetFileList({}));
	const auto list = proto::parseFileList(t.frame(proto::op::kFileList));
	std::size_t seen = 0;
	for (const proto::FileItem &item : list.items)
		seen += item.name == "one" || item.name == "two" || item.name == "first" ||
		        item.name == "second" || item.name == "empty";
	CHECK(seen == 5);
	t.send(proto::op::kMoveToTrash, Bytes());
	const Bytes answer = t.frame(proto::op::kError);
	CHECK(loadBe16(&answer[2]) == 4);
}

void testUnknownRequest()
{
	section("a request this server does not have");
	Running run;
	Login a(run, "admin", "secret");
	a.link.send(1106, Bytes()); // the folder access list
	for (;;) {
		const Bytes answer = a.link.frame(proto::op::kError);
		if (loadBe32(&answer[4]) != 1106)
			continue; // the answer to the 100
		CHECK(loadBe16(&answer[0]) == 1 && loadBe16(&answer[2]) == 4);
		break;
	}
}

void testPuttingOut()
{
	section("who is disconnected loses the transfers too");
	Running run;
	writeFile(run.top + "/share/large", pattern(30000000, 5));
	Login admin(run, "admin", "secret");
	Login guest(run, "guest", "");
	Raw t = guest.transfer(run);
	t.send(proto::op::kDownload, *proto::buildDownloadRequest({"large"}, true));
	t.frame(proto::op::kDownloadReply);

	Writer w(0x18);
	w.setU32(0x00, guest.userId);
	w.setU32(0x08, 60);
	w.setU8(0x14, 3);
	w.str("out");
	admin.link.send(srv::chat::op::kDisconnectUser, w.take());
	CHECK(loadBe32(admin.link.frame(proto::op::kUserDeparted).data()) == guest.userId);
	CHECK(guest.link.closed());
	CHECK(t.closed());
	// The ban asked for does not hold here: loopback is never banned.
	Probe again;
	again->connect(run.guest("Gast"));
	again.next<ServerInfo>();
}

void testAccountsFile()
{
	section("the accounts file changed by another program");
	Running run;
	srv::Accounts tool(run.top + "/data/accounts");
	std::string error;
	CHECK(tool.load(error));
	const auto user = tool.classByName("User");
	CHECK(user && tool.add("anna", "Anna K.", "first", *user, error));

	ConnectOptions options = run.guest("Anna");
	options.login = "anna";
	options.password = "first";
	Probe a;
	a->connect(options);
	const std::uint64_t id = a.next<ServerInfo>().userId;

	// What the server wrote at that login, the tool keeps.
	CHECK(tool.setPassword("anna", "second", error));
	CHECK(tool.exact("anna")->details.lastLogin != 0);
	Probe b;
	b->connect(options);
	b.next<Disconnected>();
	options.password = "second";
	b->connect(options);
	CHECK(b.next<ServerInfo>().userId != id);

	CHECK(tool.remove("anna", error));
	a.next<Disconnected>();
	b.next<Disconnected>();
}

} // namespace

int main()
{
	std::signal(SIGPIPE, SIG_IGN);
	testLoginAndChat();
	testNoLogin();
	testFiles();
	testNews();
	testFolderRules();
	testResume();
	testFolderTransfer();
	testUnknownRequest();
	testPuttingOut();
	testAccountsFile();
	std::puts("ok");
	return 0;
}
