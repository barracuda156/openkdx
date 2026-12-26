#include <kdx/client.hpp>

#include <poll.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

using namespace kdx;

namespace {

const char *const kUsage =
	"usage: kdx-cli [options] HOST[:PORT] COMMAND [ARGS] [-- COMMAND [ARGS]]...\n"
	"\n"
	"options:\n"
	"  --login NAME       account name (default: guest)\n"
	"  --password TEXT    password (default: none)\n"
	"  --name NAME        name shown to other users (default: the login)\n"
	"  --timeout SECONDS  how long to wait for each answer (default: 30)\n"
	"  --tracker          HOST is a tracker, not a server (default port: 10800); only\n"
	"                     the commands tracker, listen and sleep make sense there\n"
	"  --verbose          also print every event as it arrives, to stderr\n"
	"\n"
	"commands:\n"
	"  info                       print the server's name, description, host name, our user id\n"
	"  users                      print the users: id, name\n"
	"  ls [PATH]                  list a folder (default: /)\n"
	"  get REMOTE [LOCAL]         download a file; LOCAL defaults to the remote name here\n"
	"  put LOCAL [FOLDER]         upload a file into a folder (default: /)\n"
	"  mkdir PATH                 create a folder (the last component is the new name)\n"
	"  rename PATH NEWNAME        rename a file or folder\n"
	"  rm PATH                    move a file or folder to the trash\n"
	"  mv PATH FOLDER             move a file or folder into another folder\n"
	"  ln PATH FOLDER             make an alias to a file or folder in another folder\n"
	"  stat [PATH]                print what the server says about a file or folder\n"
	"  chat TEXT                  say something in the public chat and wait for the echo\n"
	"  pm USERID TEXT             send a private message\n"
	"  listen SECONDS             print chat, private messages and user changes for a while\n"
	"  groups                     list the news groups: id, messages, name, description\n"
	"  news GROUPID               list the messages of a group: id, date, from, title\n"
	"  read GROUPID ID            print a news message\n"
	"  post GROUPID TITLE TEXT    post a news message\n"
	"  tracker [GROUP]            on a tracker: list the groups (servers, name, description)\n"
	"                             or a group's servers (users, online since, address, name,\n"
	"                             description)\n"
	"  sleep SECONDS              do nothing for a while (the connection stays up)\n"
	"\n"
	"Commands are separated by a literal -- argument and run in order on one connection.\n";

struct Usage : std::runtime_error {
	using std::runtime_error::runtime_error;
};

struct Error : std::runtime_error {
	using std::runtime_error::runtime_error;
};

struct Command {
	std::string name;
	std::vector<std::string> args;
};

struct Options {
	ConnectOptions connect;
	double timeout = 30;
	bool verbose = false;
	bool help = false;
	std::vector<Command> commands;
};

struct Spec {
	const char *name;
	std::size_t min;
	std::size_t max;
	const char *kinds; // per argument: u unsigned number, s seconds, - anything
};

const Spec kSpecs[] = {
	{"info", 0, 0, ""},      {"users", 0, 0, ""},      {"ls", 0, 1, "-"},
	{"get", 1, 2, "--"},     {"put", 1, 2, "--"},      {"mkdir", 1, 1, "-"},
	{"rename", 2, 2, "--"},  {"rm", 1, 1, "-"},        {"mv", 2, 2, "--"},
	{"chat", 1, 1, "-"},     {"pm", 2, 2, "u-"},       {"listen", 1, 1, "s"},
	{"groups", 0, 0, ""},    {"news", 1, 1, "u"},      {"read", 2, 2, "uu"},
	{"post", 3, 3, "u--"},   {"sleep", 1, 1, "s"},     {"ln", 2, 2, "--"},
	{"stat", 0, 1, "-"},     {"tracker", 0, 1, "-"},
};

bool parseUnsigned(const std::string &text, std::uint32_t &value)
{
	if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos)
		return false;
	errno = 0;
	const unsigned long long v = std::strtoull(text.c_str(), nullptr, 10);
	if (errno != 0 || v > std::numeric_limits<std::uint32_t>::max())
		return false;
	value = static_cast<std::uint32_t>(v);
	return true;
}

bool parseSeconds(const std::string &text, double &value)
{
	if (text.empty())
		return false;
	char *end = nullptr;
	const double v = std::strtod(text.c_str(), &end);
	if (*end != '\0' || !std::isfinite(v) || v < 0)
		return false;
	value = v;
	return true;
}

void parseHost(const std::string &text, ConnectOptions &options)
{
	if (!parseAddress(text, options))
		throw Usage("bad address: " + text);
}

void checkCommand(const Command &command)
{
	for (const Spec &spec : kSpecs) {
		if (command.name != spec.name)
			continue;
		const std::size_t count = command.args.size();
		if (count < spec.min)
			throw Usage(command.name + ": too few arguments");
		if (count > spec.max)
			throw Usage(command.name + ": too many arguments");
		for (std::size_t i = 0; i < count; ++i) {
			std::uint32_t number;
			double seconds;
			if (spec.kinds[i] == 'u' && !parseUnsigned(command.args[i], number))
				throw Usage(command.name + ": not a number: " + command.args[i]);
			if (spec.kinds[i] == 's' && !parseSeconds(command.args[i], seconds))
				throw Usage(command.name + ": not a number of seconds: " + command.args[i]);
		}
		return;
	}
	throw Usage("unknown command: " + command.name);
}

Options parseArgs(int argc, char **argv)
{
	Options options;
	int i = 1;
	for (; i < argc; ++i) {
		const std::string arg = argv[i];
		if (arg == "--help" || arg == "-h") {
			options.help = true;
			return options;
		}
		if (arg == "--verbose") {
			options.verbose = true;
			continue;
		}
		if (arg == "--tracker") {
			options.connect.tracker = true;
			continue;
		}
		if (arg.compare(0, 2, "--") != 0 || arg.size() == 2)
			break;
		if (arg != "--login" && arg != "--password" && arg != "--name" && arg != "--timeout")
			throw Usage("unknown option: " + arg);
		if (++i >= argc)
			throw Usage("missing value for " + arg);
		const std::string value = argv[i];
		if (arg == "--login") {
			options.connect.login = value;
		} else if (arg == "--password") {
			options.connect.password = value;
		} else if (arg == "--name") {
			options.connect.name = value;
		} else if (!parseSeconds(value, options.timeout) || options.timeout <= 0) {
			throw Usage("bad timeout: " + value);
		}
	}
	if (i >= argc)
		throw Usage("missing host");
	parseHost(argv[i++], options.connect);

	Command command;
	bool open = false;
	for (; i <= argc; ++i) {
		const bool separator = i == argc || std::string(argv[i]) == "--";
		if (separator) {
			if (!open)
				throw Usage(i == argc && options.commands.empty() ? "missing command"
				                                                  : "empty command");
			checkCommand(command);
			options.commands.push_back(command);
			command = Command();
			open = false;
		} else if (!open) {
			command.name = argv[i];
			open = true;
		} else {
			command.args.push_back(argv[i]);
		}
	}
	return options;
}

std::string clean(const std::string &text, bool multiline = false)
{
	std::string out;
	out.reserve(text.size());
	for (std::size_t i = 0; i < text.size(); ++i) {
		const unsigned char c = static_cast<unsigned char>(text[i]);
		if (c == '\r' && multiline) {
			if (i + 1 < text.size() && text[i + 1] == '\n')
				continue;
			out += '\n';
		} else if ((c == '\n' || c == '\t') && multiline) {
			out += static_cast<char>(c);
		} else if (c < 0x20 || c == 0x7f) {
			out += '?';
		} else {
			out += static_cast<char>(c);
		}
	}
	return out;
}

std::string formatDate(std::int64_t seconds)
{
	std::time_t t = static_cast<std::time_t>(seconds);
	struct tm parts;
	char buffer[32];
	if (seconds == 0 || !gmtime_r(&t, &parts) ||
	    std::strftime(buffer, sizeof buffer, "%Y-%m-%d %H:%M", &parts) == 0)
		return std::string(16, ' ');
	return buffer;
}

std::string chatLine(const std::string &from, const std::string &text)
{
	if (from.empty())
		return "* " + clean(text, true);
	return "<" + clean(from) + "> " + clean(text, true);
}

struct Describe {
	std::string operator()(const Connected &e) const { return "Connected " + clean(e.server); }
	std::string operator()(const Disconnected &e) const
	{
		return "Disconnected \"" + clean(e.reason) + "\"";
	}
	std::string operator()(const ServerInfo &e) const
	{
		return "ServerInfo " + clean(e.name) + " host=" + clean(e.hostname) +
		       " user=" + std::to_string(e.userId);
	}
	std::string operator()(const ChatLine &e) const
	{
		return "ChatLine " + clean(e.from) + " (" + std::to_string(e.userId) + "): " +
		       clean(e.text);
	}
	std::string operator()(const PrivateMessage &e) const
	{
		return "PrivateMessage " + clean(e.from) + " (" + std::to_string(e.userId) +
		       "): " + clean(e.text);
	}
	std::string operator()(const DirListing &e) const
	{
		return "DirListing " + clean(formatPath(e.path)) + " " +
		       std::to_string(e.entries.size()) + " entries" +
		       (e.error.empty() ? "" : " error: " + clean(e.error));
	}
	std::string operator()(const UserListChanged &e) const
	{
		return "UserListChanged " + std::to_string(e.users.size()) + " users";
	}
	std::string operator()(const TransferProgress &e) const
	{
		static const char *const states[] = {"active", "done", "failed", "cancelled"};
		return "TransferProgress " + std::to_string(e.id) + " " + states[static_cast<int>(e.state)] +
		       " " + std::to_string(e.done) + "/" + std::to_string(e.total) +
		       (e.error.empty() ? "" : " error: " + clean(e.error));
	}
	std::string operator()(const NewsGroupList &e) const
	{
		return "NewsGroupList " + std::to_string(e.groups.size()) + " groups";
	}
	std::string operator()(const NewsMessageList &e) const
	{
		return "NewsMessageList group " + std::to_string(e.groupId) + " " +
		       std::to_string(e.messages.size()) + " messages";
	}
	std::string operator()(const NewsBody &e) const
	{
		return "NewsBody " + std::to_string(e.groupId) + "/" + std::to_string(e.id);
	}
	std::string operator()(const NewsChanged &e) const
	{
		return "NewsChanged group " + std::to_string(e.groupId) + " messages " +
		       std::to_string(e.messages);
	}
	std::string operator()(const Failure &e) const
	{
		return "Failure " + clean(e.action) + ": " + clean(e.reason);
	}
	std::string operator()(const Greeting &e) const { return "Greeting " + clean(e.text); }
	std::string operator()(const FileInfo &e) const
	{
		return "FileInfo " + clean(formatPath(e.path)) + (e.error.empty() ? "" : ": " + clean(e.error));
	}
	std::string operator()(const TrackerGroupList &e) const
	{
		return "TrackerGroupList " + std::to_string(e.groups.size()) +
		       (e.error.empty() ? "" : ": " + clean(e.error));
	}
	std::string operator()(const TrackerServerList &e) const
	{
		return "TrackerServerList " + clean(e.group) + " " + std::to_string(e.servers.size()) +
		       (e.error.empty() ? "" : ": " + clean(e.error));
	}
};

class Session {
public:
	Session(const Options &options)
		: client_(makeClient()), options_(options), timeout_(options.timeout)
	{
		ownName_ = options.connect.name.empty() ? options.connect.login : options.connect.name;
	}

	void open()
	{
		started_ = true;
		client_->connect(options_.connect);
		expect([](const Event &e) { return std::holds_alternative<Connected>(e); },
		       "the server to accept the login");
		if (!options_.connect.tracker && !waitFor([this](const Event &) { return haveInfo_; }, timeout_))
			std::cerr << "kdx-cli: warning: no server info received\n";
	}

	void close()
	{
		if (!started_ || disconnected_)
			return;
		client_->disconnect();
		Event event;
		const Time deadline = Clock::now() + fromSeconds(2);
		while (next(event, deadline))
			if (std::holds_alternative<Disconnected>(event))
				break;
	}

	void run(const Command &command)
	{
		const std::string &name = command.name;
		const std::vector<std::string> &a = command.args;
		const auto number = [&](std::size_t i) {
			std::uint32_t v = 0;
			parseUnsigned(a[i], v);
			return v;
		};
		const auto seconds = [&](std::size_t i) {
			double v = 0;
			parseSeconds(a[i], v);
			return v;
		};
		if (name == "info")
			info();
		else if (name == "users")
			users();
		else if (name == "ls")
			ls(a.empty() ? "/" : a[0]);
		else if (name == "get")
			get(a[0], a.size() > 1 ? a[1] : "");
		else if (name == "put")
			put(a[0], a.size() > 1 ? a[1] : "/");
		else if (name == "mkdir")
			mkdir(a[0]);
		else if (name == "rename")
			rename(a[0], a[1]);
		else if (name == "rm")
			rm(a[0]);
		else if (name == "mv")
			mv(a[0], a[1]);
		else if (name == "ln")
			ln(a[0], a[1]);
		else if (name == "stat")
			stat(a.empty() ? "/" : a[0]);
		else if (name == "chat")
			chat(a[0]);
		else if (name == "pm")
			pm(number(0), a[1]);
		else if (name == "listen")
			listen(seconds(0));
		else if (name == "tracker" && a.empty())
			trackerGroups();
		else if (name == "tracker")
			trackerServers(a[0]);
		else if (name == "groups")
			groups();
		else if (name == "news")
			news(number(0));
		else if (name == "read")
			read(number(0), number(1));
		else if (name == "post")
			post(number(0), a[1], a[2]);
		else if (name == "sleep")
			waitFor([](const Event &) { return false; }, seconds(0));
	}

private:
	using Clock = std::chrono::steady_clock;
	using Time = Clock::time_point;

	static Clock::duration fromSeconds(double seconds)
	{
		return std::chrono::duration_cast<Clock::duration>(
			std::chrono::duration<double>(seconds));
	}

	void note(const Event &event)
	{
		if (options_.verbose)
			std::cerr << "event: " << std::visit(Describe(), event) << '\n';
		if (const auto *e = std::get_if<ServerInfo>(&event)) {
			info_ = *e;
			haveInfo_ = true;
		} else if (const auto *e2 = std::get_if<UserListChanged>(&event)) {
			users_ = e2->users;
		} else if (const auto *e3 = std::get_if<Disconnected>(&event)) {
			disconnected_ = true;
			closeReason_ = e3->reason;
		}
	}

	bool next(Event &event, Time deadline)
	{
		for (;;) {
			if (client_->poll(event)) {
				note(event);
				return true;
			}
			const long long left = std::chrono::duration_cast<std::chrono::milliseconds>(
				deadline - Clock::now()).count();
			if (left <= 0)
				return false;
			pollfd p = {client_->notifyFd(), POLLIN, 0};
			if (::poll(&p, 1, static_cast<int>(std::min<long long>(left, 1000))) < 0 &&
			    errno != EINTR)
				throw Error("poll failed");
		}
	}

	[[noreturn]] void lost() const
	{
		throw Error(closeReason_.empty() ? "disconnected" : clean(closeReason_));
	}

	template <class Done> bool waitFor(Done done, double seconds)
	{
		if (disconnected_)
			lost();
		window_ = seconds;
		deadline_ = Clock::now() + fromSeconds(seconds);
		Event event;
		while (next(event, deadline_)) {
			if (std::holds_alternative<Disconnected>(event))
				lost();
			if (done(event))
				return true;
		}
		return false;
	}

	void touch() { deadline_ = Clock::now() + fromSeconds(window_); }

	template <class Done> void expect(Done done, const std::string &what)
	{
		if (!waitFor(done, timeout_))
			throw Error("timed out waiting for " + what);
	}

	void info()
	{
		if (!haveInfo_)
			throw Error("no server info");
		std::cout << "name: " << clean(info_.name) << '\n'
		          << "description: " << clean(info_.description, true) << '\n'
		          << "host: " << clean(info_.hostname) << '\n'
		          << "user id: " << info_.userId << '\n';
	}

	void users()
	{
		for (const User &user : users_)
			std::cout << user.id << '\t' << clean(user.name) << '\n';
	}

	void ls(const std::string &arg)
	{
		const Path path = parsePath(arg);
		client_->listDir(path);
		DirListing listing;
		expect([&](const Event &e) {
			const auto *l = std::get_if<DirListing>(&e);
			if (!l || l->path != path)
				return false;
			listing = *l;
			return true;
		}, "the listing of " + clean(formatPath(path)));
		if (!listing.error.empty())
			throw Error("ls: " + clean(listing.error));
		for (const DirEntry &entry : listing.entries) {
			std::cout << (entry.isDir ? 'd' : '-') << ' ' << std::setw(12);
			if (entry.isDir)
				std::cout << "";
			else
				std::cout << entry.size;
			std::cout << ' ' << formatDate(entry.modified) << ' ' << clean(entry.name);
			if (entry.isAlias)
				std::cout << " (alias)";
			if (!entry.type.empty())
				std::cout << " [" << clean(entry.type) << ']';
			std::cout << '\n';
		}
	}

	void transfer(std::uint32_t id, const char *verb)
	{
		const Time start = Clock::now();
		Time reported = start;
		TransferProgress last;
		expect([&](const Event &e) {
			const auto *t = std::get_if<TransferProgress>(&e);
			if (!t || t->id != id)
				return false;
			touch();
			last = *t;
			if (t->state != TransferState::Active)
				return true;
			const Time now = Clock::now();
			if (now - reported >= std::chrono::seconds(1)) {
				reported = now;
				std::cerr << verb << ": " << t->done << " / " << t->total << " bytes\n";
			}
			return false;
		}, std::string("progress of the ") + verb);
		if (last.state == TransferState::Failed)
			throw Error(std::string(verb) + ": " +
			            (last.error.empty() ? "failed" : clean(last.error)));
		if (last.state == TransferState::Cancelled)
			throw Error(std::string(verb) + ": cancelled");
		const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
		const double rate = elapsed > 0 ? static_cast<double>(last.done) / 1024 / elapsed : 0;
		char line[128];
		std::snprintf(line, sizeof line, "%llu bytes in %.2f s, %.1f KB/s",
		              static_cast<unsigned long long>(last.done), elapsed, rate);
		std::cout << line << '\n';
	}

	void get(const std::string &remote, const std::string &local)
	{
		const Path path = parsePath(remote);
		if (path.empty())
			throw Error("get: no file named");
		const std::string file = local.empty() ? localFileName(path.back()) : local;
		transfer(client_->download(path, file), "get");
	}

	void put(const std::string &local, const std::string &folder)
	{
		transfer(client_->upload(local, parsePath(folder)), "put");
	}

	void change(const char *action, const std::vector<Path> &folders)
	{
		bool failed = false;
		std::string reason;
		expect([&](const Event &e) {
			if (const auto *f = std::get_if<Failure>(&e)) {
				if (f->action != action)
					return false;
				failed = true;
				reason = f->reason;
				return true;
			}
			const auto *l = std::get_if<DirListing>(&e);
			if (!l || std::find(folders.begin(), folders.end(), l->path) == folders.end())
				return false;
			failed = !l->error.empty();
			reason = l->error;
			return true;
		}, std::string("the answer to ") + action);
		if (failed)
			throw Error(std::string(action) + ": " + (reason.empty() ? "refused" : clean(reason)));
		std::cout << "ok\n";
	}

	static Path split(const std::string &text, std::string &name)
	{
		Path path = parsePath(text);
		if (path.empty())
			throw Error("no item named: " + clean(text));
		name = path.back();
		path.pop_back();
		return path;
	}

	void mkdir(const std::string &arg)
	{
		std::string name;
		const Path parent = split(arg, name);
		client_->createFolder(parent, name);
		change("create folder", {parent});
	}

	void rename(const std::string &arg, const std::string &newName)
	{
		std::string name;
		const Path parent = split(arg, name);
		Path item = parent;
		item.push_back(name);
		client_->rename(item, newName);
		change("rename", {parent});
	}

	void rm(const std::string &arg)
	{
		std::string name;
		const Path parent = split(arg, name);
		client_->moveToTrash(parent, {name});
		change("delete", {parent});
	}

	void mv(const std::string &arg, const std::string &folder)
	{
		std::string name;
		const Path parent = split(arg, name);
		const Path destination = parsePath(folder);
		client_->move(parent, {name}, destination);
		change("move", {parent, destination});
	}

	void ln(const std::string &arg, const std::string &folder)
	{
		std::string name;
		const Path parent = split(arg, name);
		const Path destination = parsePath(folder);
		client_->alias(parent, {name}, destination);
		change("alias", {destination});
	}

	void stat(const std::string &arg)
	{
		const Path path = parsePath(arg);
		client_->getInfo(path);
		FileInfo info;
		expect([&](const Event &e) {
			const auto *i = std::get_if<FileInfo>(&e);
			if (!i || i->path != path)
				return false;
			info = *i;
			return true;
		}, "the information about " + clean(formatPath(path)));
		if (!info.error.empty())
			throw Error("stat: " + clean(info.error));
		std::cout << "name: " << clean(info.entry.name) << '\n'
		          << "kind: " << (info.entry.isAlias ? "alias to a " : "")
		          << (info.entry.isDir ? "folder" : "file") << '\n'
		          << "type: " << clean(info.entry.type) << '\n';
		if (!info.entry.isDir)
			std::cout << "size: " << info.entry.size << '\n';
		std::cout << "created: " << formatDate(info.created) << '\n'
		          << "modified: " << formatDate(info.entry.modified) << '\n';
	}

	void chat(const std::string &text)
	{
		client_->sendChat(text);
		ChatLine echo;
		expect([&](const Event &e) {
			const auto *c = std::get_if<ChatLine>(&e);
			if (!c || !(c->from == ownName_ ||
			            (haveInfo_ && c->userId != 0 && c->userId == info_.userId)))
				return false;
			echo = *c;
			return true;
		}, "the chat echo");
		std::cout << chatLine(echo.from, echo.text) << '\n';
	}

	void pm(std::uint32_t userId, const std::string &text)
	{
		client_->sendPrivateMessage(userId, text);
		std::string reason;
		const bool refused = waitFor([&](const Event &e) {
			const auto *f = std::get_if<Failure>(&e);
			if (!f || f->action != "private message")
				return false;
			reason = f->reason;
			return true;
		}, 2);
		if (refused)
			throw Error("private message: " + (reason.empty() ? "refused" : clean(reason)));
		std::cout << "sent\n";
	}

	void listen(double seconds)
	{
		waitFor([](const Event &e) {
			if (const auto *c = std::get_if<ChatLine>(&e)) {
				std::cout << chatLine(c->from, c->text) << '\n';
			} else if (const auto *g = std::get_if<Greeting>(&e)) {
				std::cout << clean(g->text, true) << '\n';
			} else if (const auto *m = std::get_if<PrivateMessage>(&e)) {
				std::cout << "[pm from " << clean(m->from) << " (" << m->userId << ")] "
				          << clean(m->text, true) << '\n';
			} else if (const auto *u = std::get_if<UserListChanged>(&e)) {
				std::cout << "* users:";
				for (const User &user : u->users)
					std::cout << ' ' << clean(user.name);
				std::cout << '\n';
			}
			return false;
		}, seconds);
	}

	// Ends a wait when the server refuses the request being waited for.
	static void failOn(const Event &e, const char *action)
	{
		const auto *f = std::get_if<Failure>(&e);
		if (f && f->action == action)
			throw Error(std::string(action) + ": " + clean(f->reason));
	}

	void trackerGroups()
	{
		client_->listTrackerGroups();
		TrackerGroupList list;
		expect([&](const Event &e) {
			const auto *l = std::get_if<TrackerGroupList>(&e);
			if (!l)
				return false;
			list = *l;
			return true;
		}, "the tracker's groups");
		if (!list.error.empty())
			throw Error("tracker: " + clean(list.error));
		for (const TrackerGroup &group : list.groups)
			std::cout << group.servers << '\t' << clean(group.name) << '\t'
			          << clean(group.description) << '\n';
	}

	void trackerServers(const std::string &group)
	{
		client_->listTrackerServers(group);
		TrackerServerList list;
		expect([&](const Event &e) {
			const auto *l = std::get_if<TrackerServerList>(&e);
			if (!l || l->group != group)
				return false;
			list = *l;
			return true;
		}, "the servers of " + clean(group));
		if (!list.error.empty())
			throw Error("tracker: " + clean(list.error));
		for (const TrackerServer &server : list.servers)
			std::cout << server.users << '\t' << formatDate(server.online) << '\t'
			          << clean(server.host) << ':' << server.port << '\t' << clean(server.name)
			          << '\t' << clean(server.description) << '\n';
	}

	void groups()
	{
		client_->listNewsGroups();
		NewsGroupList list;
		expect([&](const Event &e) {
			failOn(e, "list news groups");
			const auto *l = std::get_if<NewsGroupList>(&e);
			if (!l)
				return false;
			list = *l;
			return true;
		}, "the news groups");
		for (const NewsGroup &group : list.groups)
			std::cout << group.id << '\t' << group.messages << '\t' << clean(group.name) << '\t'
			          << clean(group.description) << '\n';
	}

	void news(std::uint32_t groupId)
	{
		client_->listNews(groupId);
		NewsMessageList list;
		expect([&](const Event &e) {
			failOn(e, "list news");
			const auto *l = std::get_if<NewsMessageList>(&e);
			if (!l || l->groupId != groupId)
				return false;
			list = *l;
			return true;
		}, "the news messages");
		for (const NewsMessage &message : list.messages)
			std::cout << message.id << '\t' << formatDate(message.posted) << '\t'
			          << clean(message.from) << '\t' << clean(message.title) << '\n';
	}

	void read(std::uint32_t groupId, std::uint32_t id)
	{
		client_->readNews(groupId, id);
		NewsBody body;
		expect([&](const Event &e) {
			failOn(e, "read news");
			const auto *b = std::get_if<NewsBody>(&e);
			if (!b || b->groupId != groupId || b->id != id)
				return false;
			body = *b;
			return true;
		}, "the news message");
		const std::string text = clean(body.text, true);
		std::cout << text;
		if (text.empty() || text.back() != '\n')
			std::cout << '\n';
	}

	void post(std::uint32_t groupId, const std::string &title, const std::string &text)
	{
		client_->postNews(groupId, title, text);
		bool failed = false;
		std::string reason;
		expect([&](const Event &e) {
			if (const auto *f = std::get_if<Failure>(&e)) {
				if (f->action != "post news")
					return false;
				failed = true;
				reason = f->reason;
				return true;
			}
			const auto *c = std::get_if<NewsChanged>(&e);
			return c && c->groupId == groupId;
		}, "the news post to be announced");
		if (failed)
			throw Error("post news: " + (reason.empty() ? "refused" : clean(reason)));
		std::cout << "ok\n";
	}

	std::unique_ptr<Client> client_;
	Options options_;
	double timeout_;
	double window_ = 0;
	Time deadline_;
	std::string ownName_;
	bool started_ = false;
	bool disconnected_ = false;
	std::string closeReason_;
	bool haveInfo_ = false;
	ServerInfo info_;
	std::vector<User> users_;
};

} // namespace

int main(int argc, char **argv)
{
	std::signal(SIGPIPE, SIG_IGN);
	std::cout << std::unitbuf;

	Options options;
	try {
		options = parseArgs(argc, argv);
	} catch (const Usage &e) {
		std::cerr << "kdx-cli: " << e.what() << "\n\n" << kUsage;
		return 2;
	}
	if (options.help) {
		std::cout << kUsage;
		return 0;
	}

	int status = 0;
	Session session(options);
	try {
		session.open();
		for (const Command &command : options.commands)
			session.run(command);
	} catch (const std::exception &e) {
		std::cerr << "kdx-cli: " << e.what() << '\n';
		status = 1;
	}
	try {
		session.close();
	} catch (const std::exception &) {
	}
	return status;
}
