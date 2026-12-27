#include "../src/server/config.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>
#include <vector>

#define CHECK(cond)                                                                   \
	do {                                                                          \
		if (!(cond)) {                                                        \
			std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
			std::exit(1);                                                 \
		}                                                                     \
	} while (0)

using kdx::ServerConfig;
using kdx::srv::loadConfig;

namespace {

std::string dir;
std::vector<std::string> made;

std::string put(const std::string &name, const std::string &content)
{
	const std::string path = dir + "/" + name;
	std::FILE *f = std::fopen(path.c_str(), "wb");
	CHECK(f);
	std::fwrite(content.data(), 1, content.size(), f);
	std::fclose(f);
	made.push_back(path);
	return path;
}

bool load(const std::string &content, ServerConfig &c, std::string &err)
{
	return loadConfig(put("t.conf", content), c, err);
}

// Expects a failure whose message names the line.
void bad(const std::string &content, int line)
{
	ServerConfig c;
	std::string err;
	CHECK(!load(content, c, err));
	const std::string mark = "t.conf:" + std::to_string(line) + ": ";
	CHECK(err.find(mark) != std::string::npos);
	CHECK(c.port == ServerConfig().port && c.name == ServerConfig().name);
}

} // namespace

int main()
{
	char tmpl[] = "/tmp/kdxcfgXXXXXX";
	CHECK(mkdtemp(tmpl));
	dir = tmpl;

	{
		ServerConfig c;
		std::string err;
		CHECK(load("# nothing\n\n   \n", c, err));
		const ServerConfig d;
		CHECK(c.name == d.name && c.port == d.port && c.maxConnections == d.maxConnections);
		CHECK(c.maxPerAddress == 16 && c.maxTransfersPerUser == 8 && c.idleTimeout == 0);
		CHECK(c.greeting.empty() && !c.followOutsideLinks && c.shareRoot.empty());
	}
	{
		ServerConfig c;
		std::string err;
		CHECK(load("  name\t=  My Server  \r\n"
		           "description = d\n"
		           "hostname = h.example\n"
		           "greeting = hello\n"
		           "bind = 127.0.0.1\n"
		           "port = 4000\n"
		           "share = /srv/share\n"
		           "data = /srv/data\n"
		           "  # comment\n"
		           "follow_outside_links = yes\n"
		           "max_connections = 10\n"
		           "max_per_address = 3\n"
		           "max_transfers_per_user = 2\n"
		           "idle_timeout = 900",
		           c, err));
		CHECK(c.name == "My Server" && c.description == "d" && c.hostname == "h.example");
		CHECK(c.greeting == "hello" && c.bindAddress == "127.0.0.1" && c.port == 4000);
		CHECK(c.shareRoot == "/srv/share" && c.dataDir == "/srv/data");
		CHECK(c.followOutsideLinks && c.maxConnections == 10 && c.maxPerAddress == 3);
		CHECK(c.maxTransfersPerUser == 2 && c.idleTimeout == 900);
		CHECK(load("follow_outside_links = no\n", c, err) && !c.followOutsideLinks);
		CHECK(c.port == 4000);
	}
	{
		ServerConfig c;
		std::string err;
		CHECK(load("greeting = \"a\\nb \\\"q\\\" c\\\\d\"  \n"
		           "name = \"  padded  \"\n"
		           "description = x\"y\n",
		           c, err));
		CHECK(c.greeting == "a\nb \"q\" c\\d");
		CHECK(c.name == "  padded  ");
		CHECK(c.description == "x\"y");
		CHECK(load("name = \"\"\n", c, err) && c.name.empty());
		CHECK(load("name = a\\nb\n", c, err) && c.name == "a\\nb");
	}
	{
		const std::string base = dir + "/t.conf";
		ServerConfig c;
		std::string err;
		put("g.txt", "one\r\ntwo\rthree\nfour");
		CHECK(load("share = rel/share\ndata = /abs/data\ngreeting_file = g.txt\n", c, err));
		CHECK(c.shareRoot == dir + "/rel/share" && c.dataDir == "/abs/data");
		CHECK(c.greeting == "one\ntwo\nthree\nfour");
		CHECK(load("greeting_file = " + dir + "/g.txt\n", c, err));
		CHECK(c.greeting == "one\ntwo\nthree\nfour");
		put("crlf.txt", "a\r\nb\r\n");
		CHECK(load("greeting_file = crlf.txt\n", c, err) && c.greeting == "a\nb\n");
		put("cr.txt", "a\rb\r");
		CHECK(load("greeting_file = cr.txt\n", c, err) && c.greeting == "a\nb\n");
		put("big.txt", std::string(65536, 'x'));
		CHECK(load("greeting_file = big.txt\n", c, err) && c.greeting.size() == 65536);
		put("big.txt", std::string(65537, 'x'));
		bad("name = a\ngreeting_file = big.txt\n", 2);
		bad("\ngreeting_file = missing.txt\n", 2);
	}
	{
		ServerConfig c;
		std::string err;
		CHECK(!loadConfig(dir + "/nope.conf", c, err));
		CHECK(err.find("nope.conf") != std::string::npos);
		put("huge.conf", std::string(1024 * 1024 + 1, '#'));
		CHECK(!loadConfig(dir + "/huge.conf", c, err));
		CHECK(err.find("huge.conf") != std::string::npos);
		put("edge.conf", std::string(1024 * 1024 - 1, '#') + "\n");
		CHECK(loadConfig(dir + "/edge.conf", c, err));
		CHECK(!loadConfig(dir, c, err));
	}

	bad("name = a\nthis is not a setting\n", 2);
	bad("# c\n\nbogus = 1\n", 3);
	bad("port = 1\nname = a\nport = 2\n", 3);
	bad("greeting = a\ngreeting_file = g.txt\n", 2);
	bad("greeting_file = g.txt\ngreeting = a\n", 2);
	bad("name = \"abc\n", 1);
	bad("name = \"abc\\\"\n", 1);
	bad("name = \"a\\tb\"\n", 1);
	bad("name = \"a\" b\n", 1);
	bad("name = " + std::string(256, 'x') + "\n", 1);
	bad("description = " + std::string(256, 'x') + "\n", 1);
	bad("hostname = " + std::string(256, 'x') + "\n", 1);
	{
		ServerConfig c;
		std::string err;
		CHECK(load("name = " + std::string(255, 'x') + "\n", c, err));
	}
	bad("follow_outside_links = maybe\n", 1);
	bad("follow_outside_links = Yes\n", 1);
	const char *numbers[] = {"port", "max_connections", "max_per_address",
	                         "max_transfers_per_user", "idle_timeout"};
	const char *tooLow[] = {"0", "0", "0", "0", nullptr};
	const char *tooHigh[] = {"65536", "100001", "100001", "1001", "86400001"};
	const char *highOk[] = {"65535", "100000", "100000", "1000", "86400000"};
	for (int i = 0; i < 5; i++) {
		const std::string key = numbers[i];
		bad("\n" + key + " = " + tooHigh[i] + "\n", 2);
		bad(key + " = -1\n", 1);
		bad(key + " = 1x\n", 1);
		bad(key + " = \n", 1);
		bad(key + " = 1 2\n", 1);
		bad(key + " = +1\n", 1);
		bad(key + " = 99999999999999999999\n", 1);
		if (tooLow[i])
			bad(key + " = " + tooLow[i] + "\n", 1);
		ServerConfig c;
		std::string err;
		CHECK(load(key + " = " + highOk[i] + "\n", c, err));
	}
	{
		ServerConfig c;
		std::string err;
		CHECK(load("idle_timeout = 0\n", c, err) && c.idleTimeout == 0);
		CHECK(load("port = 1\n", c, err) && c.port == 1);
	}

	for (const std::string &p : made)
		::unlink(p.c_str());
	::rmdir(dir.c_str());
	return 0;
}
