// The server as a whole, with the real client talking to it over loopback.

#include "check.hpp"
#include "server/accounts.hpp"

#include <kdx/server.hpp>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <dirent.h>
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

} // namespace

int main()
{
	std::signal(SIGPIPE, SIG_IGN);
	testLoginAndChat();
	testFiles();
	testNews();
	std::puts("ok");
	return 0;
}
