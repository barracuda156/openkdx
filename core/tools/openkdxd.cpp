// openkdxd: the KDX server as a program, and the tool for its accounts.

#include "server/accounts.hpp"
#include "server/config.hpp"

#include <kdx/server.hpp>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <climits>
#include <sys/resource.h>
#include <termios.h>
#include <unistd.h>

namespace {

const char kUsage[] =
    "usage: openkdxd [options]                      run the server\n"
    "       openkdxd [options] account list\n"
    "       openkdxd [options] account add LOGIN [--real-name TEXT] [--class NAME]\n"
    "       openkdxd [options] account password LOGIN\n"
    "       openkdxd [options] account remove LOGIN\n"
    "\n"
    "options:\n"
    "  -c, --config FILE     read settings from FILE\n"
    "      --share DIR       the folder to share\n"
    "      --data DIR        where the server keeps accounts and news\n"
    "      --port N          the port to listen on (10700)\n"
    "      --bind ADDRESS    the address to listen on (every one)\n"
    "      --name TEXT       the server's name\n"
    "      --password-file FILE   for account add and password: the first line\n"
    "                        of FILE is the password; without it the password\n"
    "                        is asked for, or read from standard input\n"
    "  -h, --help            this text\n"
    "\n"
    "Options after -c override the file. A server needs --share and --data,\n"
    "from the file or the command line. An account that is added without\n"
    "--class is a User; the classes of a fresh server are Administrator, User\n"
    "and Guest.\n";

kdx::Server *running = nullptr;
volatile std::sig_atomic_t signalled = 0;

void onSignal(int)
{
	signalled = 1;
	if (running)
		running->stop();
}

void logLine(const std::string &line)
{
	char stamp[32];
	const std::time_t now = std::time(nullptr);
	std::tm parts{};
	localtime_r(&now, &parts);
	std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", &parts);
	std::fprintf(stderr, "%s %s\n", stamp, line.c_str());
}

// Each caller takes a descriptor and a transfer two; 10.6 starts with 256.
void raiseFileLimit(unsigned connections)
{
	rlimit limit{};
	if (getrlimit(RLIMIT_NOFILE, &limit) != 0)
		return;
	rlim_t wanted = static_cast<rlim_t>(connections) * 2 + 64;
#ifdef __APPLE__
	wanted = std::min<rlim_t>(wanted, OPEN_MAX);
#endif
	if (limit.rlim_max != RLIM_INFINITY)
		wanted = std::min(wanted, limit.rlim_max);
	if (limit.rlim_cur != RLIM_INFINITY && limit.rlim_cur < wanted) {
		limit.rlim_cur = wanted;
		setrlimit(RLIMIT_NOFILE, &limit);
	}
}

[[noreturn]] void fail(const std::string &why)
{
	std::fprintf(stderr, "openkdxd: %s\n", why.c_str());
	std::exit(1);
}

bool readHidden(const char *prompt, std::string &out)
{
	termios old{};
	const bool tty = isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &old) == 0;
	if (tty) {
		std::fputs(prompt, stderr);
		std::fflush(stderr);
		termios quiet = old;
		quiet.c_lflag &= ~static_cast<tcflag_t>(ECHO);
		tcsetattr(STDIN_FILENO, TCSAFLUSH, &quiet);
	}
	const bool ok = static_cast<bool>(std::getline(std::cin, out));
	if (tty) {
		tcsetattr(STDIN_FILENO, TCSAFLUSH, &old);
		std::fputc('\n', stderr);
	}
	if (!out.empty() && out.back() == '\r')
		out.pop_back();
	return ok;
}

std::string askPassword(const std::string &file)
{
	std::string password;
	if (!file.empty()) {
		std::ifstream in(file);
		if (!in || !std::getline(in, password))
			fail("cannot read a password from " + file);
		if (!password.empty() && password.back() == '\r')
			password.pop_back();
		return password;
	}
	if (!readHidden("Password: ", password))
		fail("no password given");
	if (isatty(STDIN_FILENO)) {
		std::string again;
		if (!readHidden("Again: ", again) || again != password)
			fail("the two passwords differ");
	}
	return password;
}

struct Options {
	kdx::ServerConfig config;
	std::string passwordFile;
	std::string realName;
	std::string className = "User";
	std::vector<std::string> words;
};

Options parse(int argc, char **argv)
{
	Options o;
	const auto value = [&](int &i) -> std::string {
		if (i + 1 >= argc)
			fail(std::string(argv[i]) + " needs a value");
		return argv[++i];
	};
	for (int i = 1; i < argc; i++) {
		const std::string a = argv[i];
		if (a == "-h" || a == "--help") {
			std::fputs(kUsage, stdout);
			std::exit(0);
		} else if (a == "-c" || a == "--config") {
			std::string error;
			if (!kdx::srv::loadConfig(value(i), o.config, error))
				fail(error);
		} else if (a == "--share") {
			o.config.shareRoot = value(i);
		} else if (a == "--data") {
			o.config.dataDir = value(i);
		} else if (a == "--port") {
			const std::string text = value(i);
			char *end = nullptr;
			const long port = std::strtol(text.c_str(), &end, 10);
			if (text.empty() || *end != '\0' || port < 1 || port > 65535)
				fail("a port is a number from 1 to 65535");
			o.config.port = static_cast<std::uint16_t>(port);
		} else if (a == "--bind") {
			o.config.bindAddress = value(i);
		} else if (a == "--name") {
			o.config.name = value(i);
		} else if (a == "--password-file") {
			o.passwordFile = value(i);
		} else if (a == "--real-name") {
			o.realName = value(i);
		} else if (a == "--class") {
			o.className = value(i);
		} else if (a.size() > 1 && a[0] == '-') {
			fail("unknown option " + a + "; see --help");
		} else {
			o.words.push_back(a);
		}
	}
	return o;
}

int accountCommand(const Options &o)
{
	if (o.config.dataDir.empty())
		fail("the accounts are kept in the data folder: give --data or a configuration file");
	kdx::srv::Accounts accounts(o.config.dataDir + "/accounts");
	std::string error;
	if (!accounts.load(error))
		fail(error);
	const std::vector<std::string> &w = o.words;
	const std::string verb = w.size() > 1 ? w[1] : "";

	if (verb == "list" && w.size() == 2) {
		for (const kdx::srv::Account &a : accounts.list())
			std::printf("%-31s %-16s %s\n", a.login.c_str(),
			            accounts.className(a.classId).c_str(), a.realName.c_str());
		return 0;
	}
	if (w.size() != 3)
		fail("see --help for the account commands");
	const std::string &login = w[2];
	bool ok;
	if (verb == "add") {
		const auto classId = accounts.classByName(o.className);
		if (!classId)
			fail("there is no class called " + o.className);
		ok = accounts.add(login, o.realName, askPassword(o.passwordFile), *classId, error);
	} else if (verb == "password") {
		ok = accounts.setPassword(login, askPassword(o.passwordFile), error);
	} else if (verb == "remove") {
		ok = accounts.remove(login, error);
	} else {
		fail("see --help for the account commands");
	}
	if (!ok)
		fail(error);
	return 0;
}

} // namespace

int main(int argc, char **argv)
{
	const Options o = parse(argc, argv);
	if (!o.words.empty()) {
		if (o.words[0] != "account")
			fail("unknown command " + o.words[0] + "; see --help");
		return accountCommand(o);
	}

	if (geteuid() == 0)
		logLine("warning: running as root; a server needs no more than its two folders");
	raiseFileLimit(o.config.maxConnections);
	const auto server = kdx::makeServer(o.config, logLine);
	std::string error;
	if (!server->start(error))
		fail(error);

	running = server.get();
	struct sigaction act {};
	act.sa_handler = onSignal;
	sigemptyset(&act.sa_mask);
	sigaction(SIGINT, &act, nullptr);
	sigaction(SIGTERM, &act, nullptr);
	std::signal(SIGPIPE, SIG_IGN);

	server->run();
	running = nullptr;
	return signalled ? 0 : 1;
}
