#include "check.hpp"
#include "test_server.hpp"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

using namespace kdx;
using kdxtest::NewsItem;
using kdxtest::TestServer;
using kdxtest::pattern;

namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

constexpr auto kWait = std::chrono::seconds(5);
constexpr auto kPrompt = std::chrono::seconds(2);
constexpr std::int64_t kT0 = 1234567890;
constexpr std::size_t kBig = 3 * 1024 * 1024 + 11;
constexpr std::uint64_t kHuge = 5ULL * 1024 * 1024 * 1024 + 123;
const std::string kUnicode = "\xc3\x9cn\xc3\xaf" "c\xc3\xb8" "d\xc3\xa9 \xe6\x96\x87\xe4\xbb\xb6";

const char *g_section = "";
std::string g_tmp;

void section(const char *name)
{
	g_section = name;
	std::fprintf(stderr, "client: %s\n", name);
}

template <class T> const char *eventName()
{
	static_assert(std::variant_size_v<Event> == 17, "name the new event");
	static const char *const names[] = {
	    "Connected",     "Disconnected", "ChatLine",        "DirListing", "UserListChanged",
	    "TransferProgress", "NewsGroupList", "NewsMessageList", "NewsBody", "ServerInfo",
	    "PrivateMessage", "NewsChanged",  "Failure",  "Greeting", "FileInfo",
	    "TrackerGroupList", "TrackerServerList",
	};
	return names[Event(std::in_place_type<T>).index()];
}

// A client and the events it gave that nobody has taken yet.
class Probe {
public:
	Probe() : client_(makeClient()) {}

	Client *operator->() const { return client_.get(); }

	milliseconds destroy()
	{
		const Clock::time_point start = Clock::now();
		client_.reset();
		return std::chrono::duration_cast<milliseconds>(Clock::now() - start);
	}

	// The oldest event of type T that pred accepts, waiting for it if needed.
	template <class T, class Pred> T next(Pred pred)
	{
		const Clock::time_point deadline = Clock::now() + kWait;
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
				std::fprintf(stderr, "%s: no %s arrived in time\n", g_section,
				             eventName<T>());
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

	template <class T> std::vector<T> takeAll()
	{
		std::vector<T> out;
		for (auto it = backlog_.begin(); it != backlog_.end();) {
			if (T *e = std::get_if<T>(&*it)) {
				out.push_back(std::move(*e));
				it = backlog_.erase(it);
			} else {
				++it;
			}
		}
		return out;
	}

	// Collects whatever arrives during ms.
	void settle(int ms)
	{
		const Clock::time_point deadline = Clock::now() + milliseconds(ms);
		while (pull(deadline))
			;
	}

private:
	bool pull(Clock::time_point deadline)
	{
		for (;;) {
			Event e;
			bool got = false;
			while (client_->poll(e)) {
				backlog_.push_back(std::move(e));
				got = true;
			}
			if (got)
				return true;
			const auto left =
			    std::chrono::duration_cast<milliseconds>(deadline - Clock::now()).count();
			if (left <= 0)
				return false;
			pollfd p{client_->notifyFd(), POLLIN, 0};
			::poll(&p, 1, static_cast<int>(left));
		}
	}

	std::unique_ptr<Client> client_;
	std::deque<Event> backlog_;
};

ConnectOptions options(const TestServer &server, const std::string &name,
                       const std::string &login = "guest", const std::string &password = "")
{
	ConnectOptions o;
	o.host = "127.0.0.1";
	o.port = server.port();
	o.login = login;
	o.password = password;
	o.name = name;
	return o;
}

bool hasUser(const std::vector<User> &users, std::uint32_t id, const std::string &name)
{
	return std::any_of(users.begin(), users.end(),
	                   [&](const User &u) { return u.id == id && u.name == name; });
}

struct Login {
	ServerInfo info;
	std::vector<User> users; // the first list that holds ourselves
};

Login login(Probe &p, const ConnectOptions &o)
{
	p->connect(o);
	CHECK(p.next<Connected>().server == o.host);
	Login out;
	out.info = p.next<ServerInfo>();
	CHECK(out.info.userId != 0);
	const std::string shown = o.name.empty() ? o.login : o.name;
	out.users = p.next<UserListChanged>([&](const UserListChanged &u) {
		             return hasUser(u.users, out.info.userId, shown);
	             }).users;
	return out;
}

// Follows a transfer to its end.
TransferProgress outcome(Probe &p, std::uint32_t id, const std::string &name)
{
	std::uint64_t done = 0;
	for (;;) {
		const TransferProgress t =
		    p.next<TransferProgress>([id](const TransferProgress &e) { return e.id == id; });
		CHECK(t.name == name);
		CHECK(t.done >= done);
		done = t.done;
		if (t.state != TransferState::Active)
			return t;
	}
}

DirListing listingOf(Probe &p, const Path &path)
{
	return p.next<DirListing>([&](const DirListing &l) { return l.path == path; });
}

bool hasEntry(const DirListing &l, const std::string &name, bool isDir)
{
	return std::any_of(l.entries.begin(), l.entries.end(), [&](const DirEntry &e) {
		return e.name == name && e.isDir == isDir;
	});
}

void checkServer(TestServer &server)
{
	const std::vector<std::string> problems = server.problems();
	for (const std::string &p : problems)
		std::fprintf(stderr, "%s: the server saw %s\n", g_section, p.c_str());
	CHECK(problems.empty());
}

// Local files.

std::string local(const std::string &name) { return g_tmp + "/" + name; }

bool fileExists(const std::string &path)
{
	struct stat st;
	return ::stat(path.c_str(), &st) == 0;
}

Bytes readFile(const std::string &path)
{
	Bytes out;
	std::FILE *f = std::fopen(path.c_str(), "rb");
	CHECK(f);
	std::uint8_t buf[65536];
	for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;)
		out.insert(out.end(), buf, buf + n);
	std::fclose(f);
	return out;
}

void writeFile(const std::string &path, const Bytes &data, std::int64_t modified)
{
	std::FILE *f = std::fopen(path.c_str(), "wb");
	CHECK(f);
	CHECK(data.empty() || std::fwrite(data.data(), 1, data.size(), f) == data.size());
	CHECK(std::fclose(f) == 0);
	timeval times[2] = {};
	times[0].tv_sec = times[1].tv_sec = static_cast<time_t>(modified);
	CHECK(::utimes(path.c_str(), times) == 0);
}

std::int64_t modifiedOf(const std::string &path)
{
	struct stat st;
	CHECK(::stat(path.c_str(), &st) == 0);
	return static_cast<std::int64_t>(st.st_mtime);
}

void removeTmp()
{
	if (g_tmp.empty())
		return;
	if (DIR *d = ::opendir(g_tmp.c_str())) {
		while (const dirent *e = ::readdir(d)) {
			const std::string name = e->d_name;
			if (name != "." && name != "..")
				::unlink(local(name).c_str());
		}
		::closedir(d);
	}
	::rmdir(g_tmp.c_str());
}

void makeTmp()
{
	const std::string path = "/tmp/kdx-client-XXXXXX";
	std::vector<char> buf(path.begin(), path.end());
	buf.push_back('\0');
	CHECK(::mkdtemp(buf.data()));
	g_tmp = buf.data();
	std::atexit(removeTmp);
}

std::vector<std::string> tmpFiles()
{
	std::vector<std::string> out;
	if (DIR *d = ::opendir(g_tmp.c_str())) {
		while (const dirent *e = ::readdir(d)) {
			const std::string name = e->d_name;
			if (name != "." && name != "..")
				out.push_back(name);
		}
		::closedir(d);
	}
	return out;
}

bool partLeft()
{
	for (const std::string &name : tmpFiles())
		if (name.size() > 5 && name.compare(name.size() - 5, 5, ".part") == 0)
			return true;
	return false;
}

Bytes bytesOf(const std::string &s) { return Bytes(s.begin(), s.end()); }

std::string numbered(const char *prefix, int i)
{
	char buf[32];
	std::snprintf(buf, sizeof buf, "%s%04d", prefix, i);
	return buf;
}

void populate(TestServer &s)
{
	s.addFolder({"docs"}, kT0);
	s.addFile({"docs", "readme.txt"}, bytesOf("hello"), kT0 + 1);
	s.addFolder({"docs", "sub"}, kT0 + 2);
	s.addFile({"docs", "sub", "deep.txt"}, pattern(100, 1), kT0 + 3);
	s.addFolder({"empty"}, kT0 + 4);
	s.addFolder({kUnicode}, kT0 + 5);
	s.addFile({kUnicode, "a/b.txt"}, pattern(33, 2), kT0 + 6);
	s.addFile({kUnicode, "caf\xc3\xa9 \xe2\x98\x95.txt"}, pattern(44, 3), kT0 + 7);
	s.addFolder({"a/b"}, kT0 + 8);
	s.addFile({"a/b", "inner.txt"}, pattern(5, 4), kT0 + 9);
	s.addHollowFile({"huge.iso"}, kHuge, kT0 + 10);
	s.addFolder({"big"}, kT0 + 11);
	for (int i = 0; i < 2000; i++) {
		const std::string name = numbered("item", i);
		if (i % 10 == 0)
			s.addFolder({"big", name}, kT0 + 100 + i);
		else
			s.addFile({"big", name}, pattern(static_cast<std::size_t>(i % 50), i), kT0 + 100 + i);
	}
	s.addFolder({"work"}, kT0 + 20);
	s.addFolder({"work", "dest"}, kT0 + 21);
	s.addFile({"work", "file.txt"}, bytesOf("work"), kT0 + 22);
}

void sameEntries(const DirListing &l, const std::vector<DirEntry> &want)
{
	CHECK(l.error.empty());
	CHECK(l.entries.size() == want.size());
	for (std::size_t i = 0; i < want.size(); i++) {
		const DirEntry &e = l.entries[i];
		CHECK(e.name == want[i].name);
		CHECK(e.isDir == want[i].isDir);
		CHECK(e.modified == want[i].modified);
		CHECK(e.isDir || e.size == want[i].size);
	}
}

// 1 and 2.
void testLogin()
{
	section("guest login");
	TestServer server;
	server.addAccount("alice", "secret");
	server.addAccount(std::string(31, 'x'), "long one");
	{
		Probe p;
		const Login l = login(p, options(server, "Tester"));
		CHECK(l.info.name == TestServer::kName);
		CHECK(l.info.description == TestServer::kDescription);
		CHECK(l.info.hostname == TestServer::kHostname);
		for (const User &u : l.users) {
			if (u.id != l.info.userId)
				continue;
			CHECK(u.foreground == 0x000000 && u.background == 0xffcc00);
			CHECK(u.icon.size() == std::size_t(kUserIconSide * kUserIconSide));
			CHECK(std::set<std::uint32_t>(u.icon.begin(), u.icon.end()).size() > 1);
		}
	}
	{
		server.setGreeting("Welcome\r\nto the \xe9 test\rserver");
		Probe p;
		login(p, options(server, "Greeted"));
		CHECK(p.next<Greeting>().text == "Welcome\nto the \xc3\xa9 test\nserver");
		server.setGreeting("");
	}
	{
		Probe p;
		login(p, options(server, ""));
	}

	section("account login");
	{
		Probe p;
		login(p, options(server, "", "alice", "secret"));
		Probe q;
		login(q, options(server, "Long", std::string(31, 'x'), "long one"));
	}

	section("refused logins");
	struct Attempt {
		const char *login;
		const char *password;
	};
	for (const Attempt &a : {Attempt{"alice", "wrong"}, Attempt{"alice", ""},
	                         Attempt{"nobody", "x"}, Attempt{"guest", "x"}}) {
		Probe p;
		p->connect(options(server, "", a.login, a.password));
		CHECK(!p.next<Disconnected>().reason.empty());
		CHECK(!p.has<Connected>());
	}
	{
		const int before = server.connections();
		for (const std::string &bad : {std::string("ab"), std::string(), std::string(32, 'y')}) {
			Probe p;
			p->connect(options(server, "", bad));
			CHECK(!p.next<Disconnected>().reason.empty());
			p.settle(50);
			CHECK(!p.has<Connected>());
		}
		CHECK(server.connections() == before);
	}

	section("nobody listening");
	{
		const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
		CHECK(fd != -1);
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		CHECK(::bind(fd, reinterpret_cast<const sockaddr *>(&a), sizeof a) == 0);
		socklen_t len = sizeof a;
		CHECK(::getsockname(fd, reinterpret_cast<sockaddr *>(&a), &len) == 0);
		::close(fd);
		ConnectOptions o = options(server, "x");
		o.port = ntohs(a.sin_port);
		Probe p;
		p->connect(o);
		CHECK(!p.next<Disconnected>().reason.empty());
		CHECK(!p.has<Connected>());
	}

	section("reconnect");
	{
		Probe p;
		const ConnectOptions o = options(server, "Again");
		const Login first = login(p, o);
		p->connect(o);
		CHECK(p.next<Disconnected>().reason.empty());
		const Login second = login(p, o);
		CHECK(second.info.userId != first.info.userId);
		p->disconnect();
		CHECK(p.next<Disconnected>().reason.empty());
		login(p, o);
		CHECK(server.waitSessions(1));
	}
	checkServer(server);
}

// 3.
void testTwoClients()
{
	section("two clients");
	TestServer server;
	Probe a, b;
	const Login la = login(a, options(server, "Alice"));
	const Login lb = login(b, options(server, "Bob"));
	const std::uint32_t ida = la.info.userId, idb = lb.info.userId;
	CHECK(ida != idb);
	CHECK(hasUser(lb.users, ida, "Alice") && hasUser(lb.users, idb, "Bob"));
	CHECK(server.waitChatters(2));
	a.next<UserListChanged>([&](const UserListChanged &u) {
		return u.users.size() == 2 && hasUser(u.users, ida, "Alice") &&
		       hasUser(u.users, idb, "Bob");
	});

	const std::string hello = "hello, \xe2\x9c\x93 everyone";
	a->sendChat(hello);
	for (Probe *p : {&a, &b}) {
		const ChatLine line = p->next<ChatLine>();
		CHECK(line.text == hello && line.from == "Alice" && line.userId == ida);
	}
	b->sendChat("and back");
	for (Probe *p : {&a, &b}) {
		const ChatLine line = p->next<ChatLine>();
		CHECK(line.text == "and back" && line.from == "Bob" && line.userId == idb);
	}

	a->sendPrivateMessage(idb, "just for Bob");
	a->sendChat("after the message");
	const PrivateMessage pm = b.next<PrivateMessage>();
	CHECK(pm.userId == ida && pm.from == "Alice" && pm.text == "just for Bob");
	a.next<ChatLine>([](const ChatLine &l) { return l.text == "after the message"; });
	b.next<ChatLine>([](const ChatLine &l) { return l.text == "after the message"; });
	CHECK(!a.has<PrivateMessage>());

	a->sendChat("one\r\ntwo\rthree\n\r\n");
	for (Probe *p : {&a, &b})
		CHECK(p->next<ChatLine>().text == "one\ntwo\nthree\n\n");
	b->sendPrivateMessage(ida, "x\r\ny\r");
	CHECK(a.next<PrivateMessage>().text == "x\ny\n");

	b->sendPrivateMessage(0x7fffffff, "to nobody");
	const Failure f = b.next<Failure>();
	CHECK(f.action == "private message" && !f.reason.empty());
	CHECK(!a.has<PrivateMessage>());

	b->disconnect();
	CHECK(b.next<Disconnected>().reason.empty());
	a.next<UserListChanged>([&](const UserListChanged &u) {
		return u.users.size() == 1 && hasUser(u.users, ida, "Alice");
	});
	CHECK(server.waitSessions(1));
	checkServer(server);
}

// 4.
void testListing()
{
	section("listing");
	TestServer server;
	populate(server);
	Probe p;
	login(p, options(server, "Lister"));

	const std::vector<Path> folders = {
	    {}, {"docs"}, {"docs", "sub"}, {"empty"}, {kUnicode}, {"a/b"}, {"big"},
	};
	for (const Path &path : folders) {
		p->listDir(path);
		const DirListing l = p.next<DirListing>();
		CHECK(l.path == path);
		sameEntries(l, server.listing(path));
	}
	{
		p->listDir({});
		const DirListing root = p.next<DirListing>();
		const auto huge = std::find_if(root.entries.begin(), root.entries.end(),
		                               [](const DirEntry &e) { return e.name == "huge.iso"; });
		CHECK(huge != root.entries.end() && !huge->isDir && huge->size == kHuge);
		CHECK(huge->modified == kT0 + 10);
		CHECK(hasEntry(root, kUnicode, true) && hasEntry(root, "a/b", true));
	}
	{
		p->listDir({kUnicode});
		const DirListing l = p.next<DirListing>();
		CHECK(hasEntry(l, "a/b.txt", false));
		CHECK(hasEntry(l, "caf\xc3\xa9 \xe2\x98\x95.txt", false));
		p->listDir({"big"});
		const DirListing big = p.next<DirListing>();
		CHECK(big.entries.size() == 2000);
		CHECK(big.entries[0].name == "item0000" && big.entries[0].isDir);
		CHECK(big.entries[1999].name == "item1999" && big.entries[1999].size == 1999 % 50);
		CHECK(big.entries[1999].modified == kT0 + 100 + 1999);
	}
	{
		p->listDir({"empty"});
		const DirListing l = p.next<DirListing>();
		CHECK(l.error.empty() && l.entries.empty());
	}
	for (const Path &path : {Path{"nowhere"}, Path{"docs", "readme.txt"}, Path{"docs", "x", "y"}}) {
		p->listDir(path);
		const DirListing l = p.next<DirListing>();
		CHECK(l.path == path && !l.error.empty() && l.entries.empty());
	}
	{
		const int sent = server.requests(proto::op::kGetFileList);
		const Path tooLong = {"docs", std::string(300, 'x')};
		p->listDir(tooLong);
		const DirListing l = p.next<DirListing>();
		CHECK(l.path == tooLong && !l.error.empty());
		CHECK(server.requests(proto::op::kGetFileList) == sent);
	}

	section("listings back to back");
	const std::vector<Path> burst = {
	    {"big"}, {}, {"nowhere"}, {"docs"}, {kUnicode}, {"empty"}, {"docs", "sub"}, {"a/b"},
	};
	for (bool ackFirst : {false, true}) {
		server.setAckBeforeData(ackFirst);
		for (const Path &path : burst)
			p->listDir(path);
		for (const Path &path : burst) {
			const DirListing l = p.next<DirListing>();
			CHECK(l.path == path);
			if (path == Path{"nowhere"})
				CHECK(!l.error.empty());
			else
				sameEntries(l, server.listing(path));
		}
	}
	server.setAckBeforeData(false);
	p.settle(50);
	CHECK(!p.has<DirListing>() && !p.has<Failure>());

	section("lists nobody asked for");
	server.setUnaskedLists(true);
	for (const Path &path : {Path{"docs"}, Path{"empty"}, Path{"nowhere"}}) {
		p->listDir(path);
		const DirListing l = p.next<DirListing>();
		CHECK(l.path == path);
		if (path == Path{"nowhere"})
			CHECK(!l.error.empty());
		else
			sameEntries(l, server.listing(path));
	}
	server.setUnaskedLists(false);
	p.settle(50);
	CHECK(!p.has<DirListing>());

	section("more listings at once than the client keeps track of");
	{
		const int count = 300;
		server.addFolder({"many"}, kT0);
		for (int i = 0; i < count; i++) {
			const std::string name = numbered("d", i);
			server.addFolder({"many", name}, kT0);
			server.addFile({"many", name, "in-" + name}, Bytes(), kT0);
		}
		const int want = server.requests(proto::op::kGetFileList) + count;
		for (int i = 0; i < count; i++)
			p->listDir({"many", numbered("d", i)});
		const Clock::time_point deadline = Clock::now() + kWait;
		while (server.requests(proto::op::kGetFileList) < want && Clock::now() < deadline)
			p.settle(10);
		p.settle(500);
		int arrived = 0;
		for (const DirListing &l : p.takeAll<DirListing>()) {
			CHECK(l.path.size() == 2 && l.error.empty() && l.entries.size() == 1);
			CHECK(l.entries[0].name == "in-" + l.path[1]);
			arrived++;
		}
		CHECK(arrived == count);
	}
	checkServer(server);
}

// 5.
void testFolderChanges()
{
	section("folder changes");
	TestServer server;
	populate(server);
	Probe p;
	login(p, options(server, "Gardener"));
	const Path work = {"work"}, dest = {"work", "dest"};

	p->createFolder(work, "new \xc3\xa9");
	DirListing l = listingOf(p, work);
	CHECK(hasEntry(l, "new \xc3\xa9", true));
	sameEntries(l, server.listing(work));

	p->rename({"work", "new \xc3\xa9"}, "renamed/1");
	l = listingOf(p, work);
	CHECK(hasEntry(l, "renamed/1", true) && !hasEntry(l, "new \xc3\xa9", true));
	CHECK(server.exists({"work", "renamed/1"}));

	p->rename({"work", "file.txt"}, "file2.txt");
	l = listingOf(p, work);
	CHECK(hasEntry(l, "file2.txt", false) && !hasEntry(l, "file.txt", false));

	p->move(work, {"renamed/1", "file2.txt"}, dest);
	const DirListing from = listingOf(p, work);
	const DirListing to = listingOf(p, dest);
	CHECK(!hasEntry(from, "renamed/1", true) && !hasEntry(from, "file2.txt", false));
	CHECK(hasEntry(to, "renamed/1", true) && hasEntry(to, "file2.txt", false));
	sameEntries(to, server.listing(dest));
	CHECK(server.exists({"work", "dest", "file2.txt"}));

	p->moveToTrash(dest, {"renamed/1"});
	l = listingOf(p, dest);
	CHECK(!hasEntry(l, "renamed/1", true) && hasEntry(l, "file2.txt", false));
	CHECK(!server.exists({"work", "dest", "renamed/1"}));

	p->alias(dest, {"file2.txt"}, work);
	l = listingOf(p, work);
	CHECK(hasEntry(l, "file2.txt", false));
	CHECK(server.exists({"work", "file2.txt"}) && server.exists({"work", "dest", "file2.txt"}));

	p->getInfo({"work", "dest", "file2.txt"});
	FileInfo info = p.next<FileInfo>();
	CHECK(info.error.empty() && info.path == Path({"work", "dest", "file2.txt"}));
	CHECK(info.entry.name == "file2.txt" && !info.entry.isDir && info.entry.type == "text/plain");
	CHECK(info.entry.size == server.listing(dest).front().size && info.created != 0);
	p->getInfo(dest);
	info = p.next<FileInfo>();
	CHECK(info.error.empty() && info.entry.name == "dest" && info.entry.isDir);
	CHECK(info.entry.type == "folder");
	p->getInfo({});
	info = p.next<FileInfo>();
	CHECK(info.error.empty() && info.path.empty() && info.entry.isDir);
	p->getInfo({"work", "ghost"});
	info = p.next<FileInfo>();
	CHECK(!info.error.empty() && info.path == Path({"work", "ghost"}));
	p->getInfo({"garbage-info"});
	info = p.next<FileInfo>();
	CHECK(!info.error.empty());
	p->getInfo({std::string(300, 'n')});
	info = p.next<FileInfo>();
	CHECK(!info.error.empty());

	p->createFolder({}, "top");
	CHECK(hasEntry(listingOf(p, {}), "top", true));
	p->moveToTrash({}, {"top"});
	CHECK(!hasEntry(listingOf(p, {}), "top", true));

	struct Refused {
		const char *action;
		std::function<void()> run;
	};
	const Refused refused[] = {
	    {"create folder", [&] { p->createFolder({"nowhere"}, "x"); }},
	    {"create folder", [&] { p->createFolder(work, "dest"); }},
	    {"rename", [&] { p->rename({"work", "ghost"}, "y"); }},
	    {"rename", [&] { p->rename({"docs", "sub"}, "readme.txt"); }},
	    {"delete", [&] { p->moveToTrash(work, {"ghost"}); }},
	    {"move", [&] { p->move(work, {"ghost"}, dest); }},
	    {"move", [&] { p->move({"docs"}, {"readme.txt"}, {"nowhere"}); }},
	    {"move", [&] { p->move({}, {"work"}, dest); }},
	    {"alias", [&] { p->alias(work, {"ghost"}, dest); }},
	    {"alias", [&] { p->alias({"docs"}, {"readme.txt"}, {"nowhere"}); }},
	    {"create folder", [&] { p->createFolder(work, std::string(300, 'n')); }},
	};
	for (const Refused &r : refused) {
		r.run();
		const Failure f = p.next<Failure>();
		CHECK(f.action == r.action && !f.reason.empty());
	}
	CHECK(server.exists({"docs", "readme.txt"}) && server.exists({"work", "dest"}));
	checkServer(server);
}

// 6.
void testDownloads()
{
	section("downloads");
	TestServer server;
	const std::size_t sizes[] = {0, 1, 15, 16, 17, 65536, 65537, kBig};
	server.addFolder({"dl"}, kT0);
	for (std::size_t i = 0; i < std::size(sizes); i++)
		server.addFile({"dl", "f" + std::to_string(sizes[i])},
		               pattern(sizes[i], static_cast<std::uint32_t>(i + 1)),
		               kT0 + 1000 * static_cast<std::int64_t>(i));
	server.addFile({"dl", "big1"}, pattern(kBig, 101), kT0);
	server.addFile({"dl", "big2"}, pattern(kBig, 102), kT0);
	server.addFolder({kUnicode}, kT0);
	server.addFile({kUnicode, "a/b \xc3\xa9.txt"}, pattern(1000, 103), kT0 + 7);
	server.addHollowFile({"huge.iso"}, kHuge, kT0);
	server.addFile({"at the root"}, pattern(999, 104), kT0 + 3);

	Probe p;
	login(p, options(server, "Downloader"));
	for (std::size_t i = 0; i < std::size(sizes); i++) {
		const std::string name = "f" + std::to_string(sizes[i]);
		const std::string file = local(name);
		const std::uint32_t id = p->download({"dl", name}, file);
		const TransferProgress t = outcome(p, id, name);
		CHECK(t.state == TransferState::Done && t.error.empty() && !t.upload);
		CHECK(t.done == t.total && t.total == sizes[i]);
		CHECK(readFile(file) == pattern(sizes[i], static_cast<std::uint32_t>(i + 1)));
		CHECK(!fileExists(file + ".part"));
		CHECK(modifiedOf(file) == kT0 + 1000 * static_cast<std::int64_t>(i));
	}
	{
		const std::string file = local("odd name");
		const std::uint32_t id = p->download({kUnicode, "a/b \xc3\xa9.txt"}, file);
		const TransferProgress t = outcome(p, id, "a/b \xc3\xa9.txt");
		CHECK(t.state == TransferState::Done && readFile(file) == pattern(1000, 103));
		CHECK(modifiedOf(file) == kT0 + 7);
	}

	section("downloads that fail");
	for (const Path &path : {Path{"dl", "missing"}, Path{"dl"}, Path{"nowhere", "x"}}) {
		const std::string file = local("missing");
		const std::uint32_t id = p->download(path, file);
		const TransferProgress t = outcome(p, id, path.back());
		CHECK(t.state == TransferState::Failed && !t.error.empty());
		CHECK(!fileExists(file) && !fileExists(file + ".part"));
	}
	{
		// The server hangs up early in a frame of more than 4 GB.
		const std::string file = local("huge.iso");
		const TransferProgress t = outcome(p, p->download({"huge.iso"}, file), "huge.iso");
		CHECK(t.state == TransferState::Failed && !t.error.empty());
		CHECK(t.total == kHuge && t.done > 0 && t.done <= 100000);
		CHECK(!fileExists(file) && !fileExists(file + ".part"));
		const std::string nowhere = local("no/such/dir");
		const TransferProgress u = outcome(p, p->download({"dl", "f17"}, nowhere), "f17");
		CHECK(u.state == TransferState::Failed && !u.error.empty());
	}
	CHECK(!partLeft());

	section("downloads over a file that exists");
	const std::string keep = local("keep");
	const Bytes kept = bytesOf("the old content");
	writeFile(keep, kept, kT0);
	{
		const TransferProgress t = outcome(p, p->download({"dl", "missing"}, keep), "missing");
		CHECK(t.state == TransferState::Failed && readFile(keep) == kept);
	}

	section("download cancelled");
	{
		server.pauseDownloads(kBig / 2);
		const std::uint32_t id = p->download({"dl", "big1"}, keep);
		CHECK(server.waitPaused(1));
		p.settle(20);
		p->cancelTransfer(id);
		const TransferProgress t = outcome(p, id, "big1");
		CHECK(t.state == TransferState::Cancelled);
		CHECK(t.done < kBig);
		CHECK(readFile(keep) == kept && !fileExists(keep + ".part"));
		server.release();
		server.pauseDownloads(0);
	}

	section("download cut off by the server");
	{
		server.pauseDownloads(kBig / 2);
		const std::uint32_t id = p->download({"dl", "big1"}, keep);
		CHECK(server.waitPaused(1));
		server.release(true);
		server.pauseDownloads(0);
		const TransferProgress t = outcome(p, id, "big1");
		CHECK(t.state == TransferState::Failed && !t.error.empty() && t.done < kBig);
		CHECK(readFile(keep) == kept && !fileExists(keep + ".part"));
		const TransferProgress u = outcome(p, p->download({"dl", "f17"}, keep), "f17");
		CHECK(u.state == TransferState::Done && readFile(keep) == pattern(17, 5));
	}

	section("disconnect during a download");
	{
		Probe q;
		login(q, options(server, "Quitter"));
		server.pauseDownloads(kBig / 2);
		const std::uint32_t id = q->download({"dl", "big2"}, local("quit"));
		CHECK(server.waitPaused(1));
		q->disconnect();
		const TransferProgress t = outcome(q, id, "big2");
		CHECK(t.state == TransferState::Cancelled);
		CHECK(q.next<Disconnected>().reason.empty());
		CHECK(!fileExists(local("quit")) && !partLeft());
		server.release();
		server.pauseDownloads(0);
	}

	section("connection lost during a download");
	{
		Probe q;
		const Login l = login(q, options(server, "Unlucky"));
		server.pauseDownloads(kBig / 2);
		const std::uint32_t id = q->download({"dl", "big2"}, local("lost"));
		CHECK(server.waitPaused(1));
		server.closeSessions(l.info.userId);
		const TransferProgress t = outcome(q, id, "big2");
		CHECK(t.state == TransferState::Failed && !t.error.empty());
		CHECK(!q.next<Disconnected>().reason.empty());
		CHECK(!fileExists(local("lost")) && !partLeft());
		server.release();
		server.pauseDownloads(0);
	}

	section("downloads asked for at once run in turn on one connection");
	{
		Probe q;
		login(q, options(server, "Queuer"));
		const int before = server.transferConnections();
		server.pauseDownloads(kBig / 3);
		const std::uint32_t one = q->download({"dl", "big1"}, local("big1"));
		const std::uint32_t gone = q->download({"dl", "f65536"}, local("gone"));
		const std::uint32_t none = q->download({"dl", "missing"}, local("none"));
		const std::uint32_t empty = q->download({"dl", "f0"}, local("empty"));
		const std::uint32_t two = q->download({"dl", "big2"}, local("big2"));
		CHECK(server.waitPaused(1));
		q.settle(50);
		CHECK(server.paused() == 1);
		CHECK(q.next<TransferProgress>([&](const auto &t) { return t.id == two; }).waiting);
		q->cancelTransfer(gone);
		const TransferProgress g = outcome(q, gone, "f65536");
		CHECK(g.state == TransferState::Cancelled && !g.waiting);
		server.pauseDownloads(0);
		server.release();
		CHECK(outcome(q, one, "big1").state == TransferState::Done);
		CHECK(outcome(q, none, "missing").state == TransferState::Failed);
		CHECK(outcome(q, empty, "f0").state == TransferState::Done);
		CHECK(outcome(q, two, "big2").state == TransferState::Done);
		CHECK(readFile(local("big1")) == pattern(kBig, 101));
		CHECK(readFile(local("big2")) == pattern(kBig, 102));
		CHECK(readFile(local("empty")).empty() && !fileExists(local("gone")));
		CHECK(server.transferConnections() == before + 1);
	}

	section("an upload does not wait for a download");
	{
		server.addFolder({"in"}, kT0);
		writeFile(local("between"), pattern(500, 11), kT0);
		server.pauseDownloads(kBig / 3);
		const std::uint32_t down = p->download({"dl", "big1"}, local("big1"));
		CHECK(server.waitPaused(1));
		CHECK(outcome(p, p->upload(local("between"), {"in"}), "between").state ==
		      TransferState::Done);
		CHECK(server.paused() == 1);
		server.pauseDownloads(0);
		server.release();
		CHECK(outcome(p, down, "big1").state == TransferState::Done);
	}

	for (const auto how : {TestServer::Reuse::HangUp, TestServer::Reuse::Refuse}) {
		section(how == TestServer::Reuse::HangUp ? "a server that hangs up after each transfer"
		                                         : "a server that refuses a second transfer");
		server.setReuse(how);
		Probe q;
		login(q, options(server, "Patient"));
		std::vector<std::uint32_t> ids;
		for (int i = 0; i < 5; i++)
			ids.push_back(q->download({"dl", "f17"}, local("shot" + std::to_string(i))));
		for (int i = 0; i < 5; i++) {
			CHECK(outcome(q, ids[i], "f17").state == TransferState::Done);
			CHECK(readFile(local("shot" + std::to_string(i))) == pattern(17, 5));
		}
		server.setReuse(TestServer::Reuse::Serve);
	}

	section("no more than 25 connections in a short time");
	{
		server.setReuse(TestServer::Reuse::HangUp);
		Probe q;
		login(q, options(server, "Many"));
		const int before = server.transferConnections();
		std::vector<std::uint32_t> ids;
		for (int i = 0; i < 26; i++)
			ids.push_back(q->download({"dl", "f17"}, local("many" + std::to_string(i))));
		for (int i = 0; i < 25; i++)
			CHECK(outcome(q, ids[i], "f17").state == TransferState::Done);
		q.settle(300);
		CHECK(server.transferConnections() == before + 25);
		q->cancelTransfer(ids[25]);
		CHECK(outcome(q, ids[25], "f17").state == TransferState::Cancelled);
		server.setReuse(TestServer::Reuse::Serve);
	}

	section("a server that leaves out the frame of the resource fork");
	{
		server.setNoForkFrame(true);
		Probe q;
		login(q, options(server, "Forkless"));
		CHECK(outcome(q, q->download({"dl", "f17"}, local("nofork")), "f17").state ==
		      TransferState::Done);
		CHECK(readFile(local("nofork")) == pattern(17, 5));
		// The file is whole and stays, even if the session ends before that.
		const std::uint32_t id = q->download({"dl", "f65537"}, local("nofork2"));
		q.next<TransferProgress>([&](const auto &t) { return t.id == id && t.done == 65537; });
		q->disconnect();
		CHECK(outcome(q, id, "f65537").state == TransferState::Done);
		CHECK(readFile(local("nofork2")) == pattern(65537, 7));
		server.setNoForkFrame(false);
	}

	section("a file with a resource fork");
	{
		server.addForkedFile({"dl", "forked"}, pattern(70000, 7), pattern(3000, 8), kT0 + 5);
		const std::string file = local("forked");
		CHECK(outcome(p, p->download({"dl", "forked"}, file), "forked").state ==
		      TransferState::Done);
		CHECK(readFile(file) == pattern(70000, 7) && modifiedOf(file) == kT0 + 5);
#ifdef __APPLE__
		CHECK(readFile(file + "/..namedfork/rsrc") == pattern(3000, 8));
#endif
		CHECK(outcome(p, p->download({"dl", "f17"}, keep), "f17").state == TransferState::Done);
	}

	section("a port of its own for transfers");
	{
		server.announcePort(server.transferPort());
		Probe q;
		login(q, options(server, "Porter"));
		CHECK(server.transfersAtPort() == 0);
		CHECK(outcome(q, q->download({"dl", "f17"}, local("port")), "f17").state ==
		      TransferState::Done);
		CHECK(server.transfersAtPort() == 1);
		server.announcePort(1); // nothing listens there
		Probe r;
		login(r, options(server, "Stranded"));
		CHECK(outcome(r, r->download({"dl", "f17"}, local("port2")), "f17").state ==
		      TransferState::Done);
		CHECK(server.transfersAtPort() == 1);
		server.announcePort(0);
	}

	section("a name that is not UTF-8");
	{
		const std::string raw = "caf\x8e.txt", shown = "caf\xc2\x8e.txt";
		server.addFile({"dl", raw}, pattern(50, 9), kT0);
		p->listDir({"dl"});
		CHECK(hasEntry(listingOf(p, {"dl"}), raw, false));
		CHECK(displayName(raw) == shown && localFileName(raw) == shown);
		CHECK(displayName(kUnicode) == kUnicode);
		CHECK(outcome(p, p->download({"dl", raw}, local("raw")), shown).state ==
		      TransferState::Done);
		CHECK(readFile(local("raw")) == pattern(50, 9));
	}

	section("download before the server info");
	{
		server.setServerInfoDelay(milliseconds(300));
		Probe q;
		q->connect(options(server, "Early"));
		q.next<Connected>();
		const std::uint32_t id = q->download({"dl", "f65537"}, local("early1"));
		const TransferProgress t = outcome(q, id, "f65537");
		CHECK(t.state == TransferState::Done);
		CHECK(readFile(local("early1")) == pattern(65537, 7));
		server.setServerInfoDelay(milliseconds(0));
	}
	{
		Probe q;
		q->connect(options(server, "Eager"));
		const std::uint32_t id = q->download({"dl", "f65537"}, local("early2"));
		const TransferProgress t = outcome(q, id, "f65537");
		CHECK(t.state == TransferState::Done);
		CHECK(readFile(local("early2")) == pattern(65537, 7));
		q.next<ServerInfo>();
	}
	{
		Probe q;
		const TransferProgress t =
		    outcome(q, q->download({"dl", "f17"}, local("unconnected")), "f17");
		CHECK(t.state == TransferState::Failed && !t.error.empty());
		q->connect(options(server, "", "guest", "wrong"));
		const std::uint32_t id = q->download({"dl", "f17"}, local("refused"));
		CHECK(!q.next<Disconnected>().reason.empty());
		const TransferProgress u = outcome(q, id, "f17");
		CHECK(u.state == TransferState::Failed && !u.error.empty());
		CHECK(!fileExists(local("unconnected")) && !fileExists(local("refused")));
	}

	section("host name with several addresses");
	{
		ConnectOptions o = options(server, "Named");
		o.host = "localhost";
		Probe q;
		login(q, o);
		const TransferProgress t =
		    outcome(q, q->download({"at the root"}, local("named")), "at the root");
		CHECK(t.state == TransferState::Done);
		CHECK(readFile(local("named")) == pattern(999, 104));
		CHECK(modifiedOf(local("named")) == kT0 + 3);
	}
	CHECK(!partLeft());
	checkServer(server);
}

// 7.
void testUploads()
{
	section("uploads");
	TestServer server;
	server.addFolder({"up"}, kT0);
	server.addFolder({"readonly"}, kT0);
	Probe p;
	login(p, options(server, "Uploader"));
	const Path up = {"up"};

	const std::size_t sizes[] = {0, 1, 16, 70000, kBig};
	for (std::size_t i = 0; i < std::size(sizes); i++) {
		const std::string name = "u" + std::to_string(sizes[i]) + ".bin";
		const Bytes data = pattern(sizes[i], static_cast<std::uint32_t>(200 + i));
		const std::int64_t when = kT0 + 77 * static_cast<std::int64_t>(i);
		writeFile(local(name), data, when);
		const std::uint32_t id = p->upload(local(name), up);
		const TransferProgress t = outcome(p, id, name);
		CHECK(t.state == TransferState::Done && t.upload && t.error.empty());
		CHECK(t.done == t.total && t.total == sizes[i]);
		const auto stored = server.upload({"up", name});
		CHECK(stored && stored->data == data);
		CHECK(stored->declared == sizes[i] && stored->offset == 0);
		CHECK(stored->frameLength == sizes[i] && stored->modified == when);
		const DirListing l = listingOf(p, up);
		CHECK(hasEntry(l, name, false));
		sameEntries(l, server.listing(up));
	}

	{
		const TransferProgress t = outcome(p, p->upload(local("u16.bin"), {}), "u16.bin");
		CHECK(t.state == TransferState::Done);
		const auto stored = server.upload({"u16.bin"});
		CHECK(stored && stored->data == pattern(16, 202));
		CHECK(hasEntry(listingOf(p, {}), "u16.bin", false));
	}

	section("a folder is listed once for a queue of uploads");
	{
		const int before = server.requests(proto::op::kGetFileList);
		std::vector<std::uint32_t> ids;
		server.pauseUploads(true);
		for (int i = 0; i < 6; i++) {
			const std::string name = "batch" + std::to_string(i);
			writeFile(local(name), pattern(100, 305), kT0);
			ids.push_back(p->upload(local(name), up));
		}
		CHECK(server.waitPaused(1));
		p.settle(20);
		server.pauseUploads(false);
		server.release();
		for (int i = 0; i < 6; i++)
			CHECK(outcome(p, ids[i], "batch" + std::to_string(i)).state == TransferState::Done);
		CHECK(hasEntry(listingOf(p, up), "batch5", false));
		p.settle(100);
		CHECK(server.requests(proto::op::kGetFileList) == before + 1);
	}

	section("upload resumed");
	{
		const Bytes data = pattern(300001, 300);
		const std::size_t held = 100000;
		server.addPartial({"up", "resume.bin"}, Bytes(data.begin(), data.begin() + held));
		writeFile(local("resume.bin"), data, kT0);
		const TransferProgress t = outcome(p, p->upload(local("resume.bin"), up), "resume.bin");
		CHECK(t.state == TransferState::Done && t.done == data.size());
		const auto stored = server.upload({"up", "resume.bin"});
		CHECK(stored && stored->data == data);
		CHECK(stored->offset == 98304 && stored->frameLength == data.size() - 98304);
		CHECK(hasEntry(listingOf(p, up), "resume.bin", false));
	}
	{
		const Bytes data = pattern(5000, 301);
		server.addPartial({"up", "whole.bin"}, data);
		writeFile(local("whole.bin"), data, kT0);
		const TransferProgress t = outcome(p, p->upload(local("whole.bin"), up), "whole.bin");
		CHECK(t.state == TransferState::Done && t.done == data.size());
		const auto stored = server.upload({"up", "whole.bin"});
		CHECK(stored && stored->data == data && stored->frameLength == 0);
	}

	{
		const Bytes data = pattern(5000, 306);
		server.addPartial({"up", "longer.bin"}, pattern(6000, 307));
		writeFile(local("longer.bin"), data, kT0);
		const TransferProgress t = outcome(p, p->upload(local("longer.bin"), up), "longer.bin");
		CHECK(t.state == TransferState::Failed && !t.error.empty());
		CHECK(!server.upload({"up", "longer.bin"}));
	}

	section("uploads that fail");
	{
		const int before = server.transferConnections();
		const std::uint32_t id = p->upload(local("not-there.bin"), up);
		const TransferProgress t =
		    p.next<TransferProgress>([id](const TransferProgress &e) { return e.id == id; });
		CHECK(t.state == TransferState::Failed && !t.error.empty() && t.upload);
		const std::string dir = g_tmp.substr(g_tmp.rfind('/') + 1);
		const TransferProgress d = outcome(p, p->upload(g_tmp, up), dir);
		CHECK(d.state == TransferState::Failed && !d.error.empty());
		p.settle(50);
		CHECK(server.transferConnections() == before);
	}
	for (const Path &folder : {Path{"readonly"}, Path{"nowhere"}}) {
		writeFile(local("refused.bin"), pattern(1000, 302), kT0);
		const TransferProgress t =
		    outcome(p, p->upload(local("refused.bin"), folder), "refused.bin");
		CHECK(t.state == TransferState::Failed && !t.error.empty());
		Path target = folder;
		target.push_back("refused.bin");
		CHECK(!server.upload(target));
	}

	section("upload cancelled");
	{
		writeFile(local("stopped.bin"), pattern(kBig, 303), kT0);
		server.pauseUploads(true);
		const std::uint32_t id = p->upload(local("stopped.bin"), up);
		CHECK(server.waitPaused(1));
		p->cancelTransfer(id);
		const TransferProgress t = outcome(p, id, "stopped.bin");
		CHECK(t.state == TransferState::Cancelled && t.upload);
		server.pauseUploads(false);
		server.release();
		writeFile(local("after.bin"), pattern(100, 304), kT0);
		const TransferProgress u = outcome(p, p->upload(local("after.bin"), up), "after.bin");
		CHECK(u.state == TransferState::Done);
		CHECK(server.upload({"up", "after.bin"})->data == pattern(100, 304));
	}
	checkServer(server);
}

// 8.
void testNews()
{
	section("news");
	TestServer server;
	server.addNewsGroup(1, "General", "talk about anything");
	server.addNewsGroup(7, "Empty \xc3\xa9", "");
	const std::string longBody = std::string(600, 'L') + " \xe2\x9c\x93 end";
	NewsItem m;
	m.id = 1;
	m.title = "Welcome";
	m.from = "Admin";
	m.login = "admin";
	m.body = "short body";
	m.posted = kT0;
	server.addNews(1, m);
	m.id = 2;
	m.title = "A long one";
	m.from = "";
	m.login = "bob";
	m.body = longBody;
	m.posted = kT0 + 60;
	server.addNews(1, m);
	m.id = 3;
	m.title = "Lines";
	m.from = "Mac";
	m.body = "first\rsecond\r\nthird";
	m.posted = kT0 + 120;
	server.addNewsGroup(9, "Mac", "old line endings");
	server.addNews(9, m);

	Probe p, q;
	login(p, options(server, "Reader"));
	login(q, options(server, "Lurker"));

	p->listNewsGroups();
	const NewsGroupList groups = p.next<NewsGroupList>();
	CHECK(groups.groups.size() == 3);
	CHECK(groups.groups[0].id == 1 && groups.groups[0].name == "General");
	CHECK(groups.groups[0].description == "talk about anything" && groups.groups[0].messages == 2);
	CHECK(groups.groups[1].id == 7 && groups.groups[1].name == "Empty \xc3\xa9");
	CHECK(groups.groups[1].messages == 0);
	CHECK(groups.groups[2].id == 9 && groups.groups[2].messages == 1);

	p->listNews(1);
	const NewsMessageList list = p.next<NewsMessageList>();
	CHECK(list.groupId == 1 && list.messages.size() == 2);
	CHECK(list.messages[0].id == 1 && list.messages[0].title == "Welcome");
	CHECK(list.messages[0].from == "Admin" && list.messages[0].posted == kT0);
	CHECK(list.messages[1].id == 2 && list.messages[1].title == "A long one");
	CHECK(list.messages[1].from == "bob" && list.messages[1].posted == kT0 + 60);
	p->listNews(7);
	const NewsMessageList none = p.next<NewsMessageList>();
	CHECK(none.groupId == 7 && none.messages.empty());
	p->listNews(9);
	CHECK(p.next<NewsMessageList>().messages.size() == 1);
	p->readNews(9, 3);
	CHECK(p.next<NewsBody>().text == "first\nsecond\nthird");
	q->readNews(9, 3);
	CHECK(q.next<NewsBody>().text == "first\nsecond\nthird");

	const int reads = server.requests(proto::op::kGetNewsMessage);
	p->readNews(1, 2);
	const NewsBody body = p.next<NewsBody>();
	CHECK(body.groupId == 1 && body.id == 2 && body.text == longBody);

	q->readNews(1, 2);
	const NewsBody fetched = q.next<NewsBody>();
	CHECK(fetched.groupId == 1 && fetched.id == 2 && fetched.text == longBody);
	CHECK(server.requests(proto::op::kGetNewsMessage) == reads + 1);

	const std::string postBody = "posted body, " + std::string(300, 'p');
	p->postNews(1, "Hello there", postBody);
	for (Probe *r : {&p, &q}) {
		const NewsChanged c = r->next<NewsChanged>();
		CHECK(c.groupId == 1 && c.messages == 3);
	}
	p->listNews(1);
	const NewsMessageList after = p.next<NewsMessageList>();
	CHECK(after.messages.size() == 3);
	CHECK(after.messages[2].title == "Hello there" && after.messages[2].from == "Reader");
	CHECK(after.messages[2].posted > 0);
	const auto stored = server.news(1, after.messages[2].id);
	CHECK(stored && stored->body == postBody && stored->login == "guest");
	q->readNews(1, after.messages[2].id);
	CHECK(q.next<NewsBody>().text == postBody);

	server.setAckBeforeData(true);
	p->listNewsGroups();
	CHECK(p.next<NewsGroupList>().groups.size() == 3);
	p->listNews(1);
	CHECK(p.next<NewsMessageList>().messages.size() == 3);
	Probe r;
	login(r, options(server, "Late"));
	r->readNews(1, 1);
	const NewsBody first = r.next<NewsBody>();
	CHECK(first.groupId == 1 && first.id == 1 && first.text == "short body");
	server.setAckBeforeData(false);

	p->listNews(99);
	CHECK(p.next<Failure>().action == "list news");
	q->readNews(1, 99);
	CHECK(q.next<Failure>().action == "read news");
	p->postNews(99, "x", "y");
	CHECK(p.next<Failure>().action == "post news");
	checkServer(server);
}

// 9.
void testRobustness()
{
	section("server closes the connection");
	{
		TestServer server;
		Probe p;
		login(p, options(server, "Dropped"));
		server.closeSessions();
		CHECK(!p.next<Disconnected>().reason.empty());
		checkServer(server);
	}

	section("garbage instead of a challenge");
	{
		Bytes junk = pattern(hs::kChallengeLen, 31337);
		hs::unscramble(junk.data(), junk.size());
		CHECK(!hs::parseChallenge(junk.data(), junk.size()));
		TestServer server;
		server.setMisbehave(TestServer::Misbehave::Garbage);
		Probe p;
		p->connect(options(server, "Confused"));
		CHECK(!p.next<Disconnected>().reason.empty());
		CHECK(!p.has<Connected>());
	}

	section("a frame of more than 64 MB");
	{
		TestServer server;
		server.setMisbehave(TestServer::Misbehave::HugeFrame);
		Probe p;
		login(p, options(server, "Flooded"));
		CHECK(!p.next<Disconnected>().reason.empty());
		CHECK(server.waitSessions(0));
	}

	section("file lists that cannot be read");
	{
		TestServer server;
		Probe p;
		login(p, options(server, "Careful"));
		for (const char *name : {"garbage-tail", "garbage-many"}) {
			p->listDir({name});
			const DirListing l = p.next<DirListing>();
			CHECK(l.path == Path{name});
			CHECK(!l.entries.empty() || !l.error.empty());
			if (!l.entries.empty())
				CHECK(l.entries.size() == 1 && l.entries[0].name == "ok.txt");
		}
		for (const char *name : {"garbage-only", "garbage-count", "garbage-short"}) {
			p->listDir({name});
			const DirListing l = p.next<DirListing>();
			CHECK(l.path == Path{name} && l.entries.empty() && !l.error.empty());
		}
		p->listDir({"garbage-none"});
		const DirListing none = p.next<DirListing>();
		CHECK(none.path == Path{"garbage-none"} && none.entries.empty() && none.error.empty());
		p->listDir({});
		CHECK(p.next<DirListing>().error.empty());
		checkServer(server);
	}

	section("a tracker");
	{
		TestServer server;
		server.setGreeting("a directory\rof servers");
		server.setTracker({
		    {"General",
		     {{"One", "the first", 0x7f000001, 10700, 3, kT0},
		      {"Tw\xc3\xb6", "", 0xc0a80a14, 10701, 0, kT0 + 60}}},
		    {"Empty", {}},
		    {"garbage", {}},
		});
		Probe p;
		ConnectOptions o;
		o.host = "127.0.0.1";
		o.port = server.port();
		o.tracker = true;
		p->connect(o);
		p.next<Connected>();
		CHECK(p.next<Greeting>().text == "a directory\nof servers");

		p->listTrackerGroups();
		const TrackerGroupList groups = p.next<TrackerGroupList>();
		CHECK(groups.error.empty() && groups.groups.size() == 3);
		CHECK(groups.groups[0].name == "General" && groups.groups[0].servers == 2);
		CHECK(groups.groups[1].name == "Empty" && groups.groups[1].servers == 0);

		p->listTrackerServers("General");
		const TrackerServerList general = p.next<TrackerServerList>();
		CHECK(general.group == "General" && general.error.empty() && general.servers.size() == 2);
		const TrackerServer &one = general.servers[0], &two = general.servers[1];
		CHECK(one.name == "One" && one.description == "the first" && one.host == "127.0.0.1" &&
		      one.port == 10700 && one.users == 3 && one.online == kT0);
		CHECK(two.name == "Tw\xc3\xb6" && two.description.empty() && two.host == "192.168.10.20" &&
		      two.port == 10701 && two.users == 0 && two.online == kT0 + 60);

		p->listTrackerServers("Empty");
		const TrackerServerList empty = p.next<TrackerServerList>();
		CHECK(empty.group == "Empty" && empty.error.empty() && empty.servers.empty());
		p->listTrackerServers("garbage");
		const TrackerServerList garbage = p.next<TrackerServerList>();
		CHECK(garbage.group == "garbage" && !garbage.error.empty() && garbage.servers.empty());

		// Nothing was said that only a server understands.
		for (std::uint32_t type : {proto::op::kSetIdentity, proto::op::kJoinChat, proto::op::kPing})
			CHECK(server.requests(type) == 0);
		p->disconnect();
		CHECK(p.next<Disconnected>().reason.empty());
		p->listTrackerGroups();
		CHECK(!p.next<TrackerGroupList>().error.empty());
		checkServer(server);

		// A server is no tracker: it has no account without a name.
		TestServer plain;
		Probe q;
		o.port = plain.port();
		q->connect(o);
		CHECK(!q.next<Disconnected>().reason.empty());
	}

	section("transfer connection refused");
	{
		TestServer server;
		server.addFile({"f"}, pattern(100, 1), kT0);
		server.setRefuseTransfers(true);
		Probe p;
		login(p, options(server, "Refused"));
		const TransferProgress t = outcome(p, p->download({"f"}, local("refused")), "f");
		CHECK(t.state == TransferState::Failed && !t.error.empty());
		CHECK(!fileExists(local("refused")) && !partLeft());
	}

	section("destroyed while connected");
	{
		TestServer server;
		Probe p;
		login(p, options(server, "Gone"));
		CHECK(p.destroy() < kPrompt);
		CHECK(server.waitSessions(0));
	}

	section("destroyed during a transfer");
	{
		TestServer server;
		server.addFile({"big"}, pattern(kBig, 5), kT0);
		server.pauseDownloads(kBig / 2);
		Probe p;
		login(p, options(server, "Hasty"));
		p->download({"big"}, local("hasty"));
		CHECK(server.waitPaused(1));
		CHECK(p.destroy() < kPrompt);
		CHECK(!fileExists(local("hasty")) && !partLeft());
		server.release();
	}

	section("destroyed while connecting");
	{
		TestServer server;
		server.setMisbehave(TestServer::Misbehave::Silent);
		Probe p;
		p->connect(options(server, "Impatient"));
		CHECK(server.waitConnections(1));
		CHECK(p.destroy() < kPrompt);
		Probe q;
		q->connect(options(server, "Hurried"));
		CHECK(q.destroy() < kPrompt);
	}
}

} // namespace

int main()
{
	std::signal(SIGPIPE, SIG_IGN);
	makeTmp();
	const Clock::time_point start = Clock::now();
	testLogin();
	testTwoClients();
	testListing();
	testFolderChanges();
	testDownloads();
	testUploads();
	testNews();
	testRobustness();
	const long long ms =
	    std::chrono::duration_cast<milliseconds>(Clock::now() - start).count();
	std::fprintf(stderr, "client: passed in %lld ms\n", ms);
}
