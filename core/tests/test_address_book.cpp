#include <kdx/address_book.hpp>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(cond)                                                                   \
	do {                                                                          \
		if (!(cond)) {                                                        \
			std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
			std::exit(1);                                                 \
		}                                                                     \
	} while (0)

using namespace kdx;

static std::string gRoot;

static void removeTree(const std::string &path)
{
	struct stat st;
	if (lstat(path.c_str(), &st) != 0)
		return;
	if (S_ISDIR(st.st_mode)) {
		DIR *d = opendir(path.c_str());
		if (d) {
			std::vector<std::string> names;
			while (struct dirent *e = readdir(d)) {
				const std::string n = e->d_name;
				if (n != "." && n != "..")
					names.push_back(n);
			}
			closedir(d);
			for (const std::string &n : names)
				removeTree(path + "/" + n);
		}
		rmdir(path.c_str());
	} else {
		unlink(path.c_str());
	}
}

static bool exists(const std::string &path)
{
	struct stat st;
	return lstat(path.c_str(), &st) == 0;
}

static void writeFile(const std::string &path, const std::string &text)
{
	std::FILE *f = std::fopen(path.c_str(), "wb");
	CHECK(f != nullptr);
	CHECK(std::fwrite(text.data(), 1, text.size(), f) == text.size());
	std::fclose(f);
}

static ConnectOptions marked()
{
	ConnectOptions o;
	o.host = "keep.example";
	o.port = 4242;
	o.login = "mylogin";
	o.password = "mypass";
	o.name = "myname";
	return o;
}

static bool untouched(const ConnectOptions &o)
{
	return o.host == "keep.example" && o.port == 4242 && o.login == "mylogin" &&
	       o.password == "mypass" && o.name == "myname";
}

static bool parses(const std::string &text, const std::string &host, unsigned port)
{
	ConnectOptions o = marked();
	if (!parseAddress(text, o))
		return false;
	return o.host == host && o.port == port && o.login == "mylogin" &&
	       o.password == "mypass" && o.name == "myname";
}

static bool refused(const std::string &text)
{
	ConnectOptions o = marked();
	return !parseAddress(text, o) && untouched(o);
}

static void parseAddresses()
{
	CHECK(kDefaultPort == 10700);
	CHECK(parses("host", "host", kDefaultPort));
	CHECK(parses("host:10701", "host", 10701));
	CHECK(parses("1.2.3.4", "1.2.3.4", kDefaultPort));
	CHECK(parses("1.2.3.4:10701", "1.2.3.4", 10701));
	CHECK(parses("[::1]", "::1", kDefaultPort));
	CHECK(parses("[::1]:10701", "::1", 10701));
	CHECK(parses("fe80::1", "fe80::1", kDefaultPort));
	CHECK(parses("host:1", "host", 1));
	CHECK(parses("host:65535", "host", 65535));
	CHECK(parses("host:00080", "host", 80));

	CHECK(refused("host:0"));
	CHECK(refused("host:65536"));
	CHECK(refused("host:99999"));
	CHECK(refused("host:123456"));
	CHECK(refused("host:"));
	CHECK(refused("host:12a"));
	CHECK(refused("host:+1"));
	CHECK(refused("host:-1"));
	CHECK(refused("[::1]:"));
	CHECK(refused("[::1]:0"));
	CHECK(refused(""));
	CHECK(refused("[]"));
	CHECK(refused("[]:10701"));
	CHECK(refused("[::1"));
	CHECK(refused("[::1]x"));
	CHECK(refused("my host"));
	CHECK(refused("my\thost"));
	CHECK(refused("host :10701"));
	CHECK(refused(":10701"));
	CHECK(refused(" "));
}

static void formatAddresses()
{
	ConnectOptions o;
	o.host = "host";
	CHECK(formatAddress(o) == "host");
	o.port = 10701;
	CHECK(formatAddress(o) == "host:10701");
	o.host = "1.2.3.4";
	CHECK(formatAddress(o) == "1.2.3.4:10701");
	o.host = "::1";
	CHECK(formatAddress(o) == "[::1]:10701");
	o.port = kDefaultPort;
	CHECK(formatAddress(o) == "::1");

	// A tracker's usual port is another one.
	ConnectOptions t;
	t.tracker = true;
	CHECK(parseAddress("tracker.example.org", t) && t.port == kTrackerPort && t.tracker);
	CHECK(formatAddress(t) == "tracker.example.org");
	CHECK(parseAddress("tracker.example.org:10700", t) && t.port == kDefaultPort);
	CHECK(formatAddress(t) == "tracker.example.org:10700");

	const char *hosts[] = {"host", "1.2.3.4", "::1", "fe80::1", "a.b.example"};
	const unsigned ports[] = {1, 80, kDefaultPort, 10701, 65535};
	for (const char *h : hosts) {
		for (unsigned p : ports) {
			ConnectOptions in;
			in.host = h;
			in.port = static_cast<std::uint16_t>(p);
			ConnectOptions back = marked();
			CHECK(parseAddress(formatAddress(in), back));
			CHECK(back.host == in.host && back.port == in.port);
		}
	}
}

static Bookmark make(const std::string &name, const std::string &address, const std::string &login,
                     const std::string &password, std::uint32_t connects, std::int64_t last)
{
	Bookmark b;
	b.name = name;
	b.address = address;
	b.login = login;
	b.password = password;
	b.connects = connects;
	b.lastConnect = last;
	return b;
}

static bool same(const Bookmark &a, const Bookmark &b)
{
	return a.name == b.name && a.address == b.address && a.login == b.login &&
	       a.password == b.password && a.connects == b.connects &&
	       a.lastConnect == b.lastConnect && a.tracker == b.tracker;
}

static bool sameItems(const std::vector<Bookmark> &a, const std::vector<Bookmark> &b)
{
	if (a.size() != b.size())
		return false;
	for (std::size_t i = 0; i < a.size(); i++)
		if (!same(a[i], b[i]))
			return false;
	return true;
}

static std::string allPrintable()
{
	std::string s;
	for (int c = 0x20; c < 0x7f; c++)
		s += static_cast<char>(c);
	return s;
}

static std::vector<Bookmark> sample()
{
	std::vector<Bookmark> v;
	v.push_back(make("", "host", "", "", 0, 0));
	v.push_back(make("My Server Name", "1.2.3.4:10701", "alice", "secret", 1, 1700000000));
	v.push_back(make("Caf\xc3\xa9 \xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e \xf0\x9f\x98\x80", "[::1]:10701",
	                 "b\xc3\xb6\x62", "p\xc3\xa4ss", 4294967295u, 4102444800LL));
	v.push_back(make("A Tracker", "tracker.example.org", "", "", 3, 1700000001));
	v.back().tracker = true;
	v.push_back(make("#not a comment", "host", "#login", "#pass", 2, 3));
	v.push_back(make("[bookmark]", "[bookmark]", "[bookmark]", "[bookmark]", 3, 4));
	v.push_back(make("a=b=c", "h=1", "l=2", "p=3=4=", 4, 5));
	v.push_back(make("back\\slash", "h\\n", "l\\r\\\\", "p\\", 5, 6));
	v.push_back(make("line\nbreak", "a\nb", "c\nd", "e\nf\n", 6, 7));
	v.push_back(make("cr\rhere", "a\rb", "c\r", "\re", 7, 8));
	v.push_back(make("crlf\r\nx", "\r\n", "\n\r", "\r\n\r\n", 8, 9));
	v.push_back(make("trailing\\", "x\\", "y\\", "z\\", 9, 10));
	v.push_back(make("  lead and trail  ", " h ", "  l  ", "  p  ", 10, 11));
	v.push_back(make("ascii", "host", "login", allPrintable(), 4294967295u, 4102444800LL));
	v.push_back(make(allPrintable(), allPrintable(), allPrintable(), "", 0, 0));
	v.push_back(make("only backslashes", "\\\\", "\\\\\\", "\\", 1, 1));
	return v;
}

static void roundTrip(const std::string &dir)
{
	const std::string file = dir + "/rt.txt";
	AddressBook out;
	std::string error;
	CHECK(out.load(file, error));
	CHECK(out.items().empty());
	CHECK(out.file() == file);
	out.items() = sample();
	CHECK(out.save(error));

	AddressBook in;
	error.clear();
	CHECK(in.load(file, error));
	CHECK(in.file() == file);
	CHECK(in.items().size() == sample().size());
	CHECK(sameItems(in.items(), out.items()));
	const std::vector<Bookmark> expected = sample();
	for (std::size_t i = 0; i < expected.size(); i++)
		CHECK(same(in.items()[i], expected[i]));

	CHECK(in.save(error));
	AddressBook again;
	CHECK(again.load(file, error));
	CHECK(sameItems(again.items(), expected));

	const std::vector<Bookmark> &constItems = static_cast<const AddressBook &>(in).items();
	CHECK(&constItems == &in.items());
}

static void loading(const std::string &dir)
{
	std::string error;
	AddressBook book;
	CHECK(book.load(dir + "/missing.txt", error));
	CHECK(book.items().empty());
	CHECK(book.file() == dir + "/missing.txt");

	const std::string rt = dir + "/rt.txt";
	CHECK(book.load(rt, error));
	CHECK(!book.items().empty());
	CHECK(book.load(dir + "/missing.txt", error));
	CHECK(book.items().empty());

	CHECK(book.load(rt, error));
	const std::size_t full = book.items().size();
	writeFile(dir + "/two.txt", "[bookmark]\nname=one\naddress=a\n\n[bookmark]\nname=two\naddress=b\n");
	CHECK(book.load(dir + "/two.txt", error));
	CHECK(book.items().size() == 2 && full != 2);
	CHECK(book.items()[0].name == "one" && book.items()[1].name == "two");

	writeFile(dir + "/empty.txt", "");
	CHECK(book.load(dir + "/empty.txt", error));
	CHECK(book.items().empty());

	const std::string hand =
	    "name=before\n"
	    "address=before\n"
	    "# a comment\r\n"
	    "\r\n"
	    "\n"
	    "[bookmark]\r\n"
	    "name=First One\r\n"
	    "# comment inside\r\n"
	    "address=1.2.3.4:10701\r\n"
	    "colour=blue\r\n"
	    "this line has no equals sign\r\n"
	    "login=alice\r\n"
	    "password=pw\\\\x\r\n"
	    "connects=7\r\n"
	    "last=1700000000\r\n"
	    "\r\n"
	    "[bookmark]\n"
	    "unknown=1\n"
	    "name=Second\n"
	    "no equals either\n"
	    "address=host\n"
	    "\n"
	    "# trailing comment\n"
	    "[bookmark]\n";
	writeFile(dir + "/hand.txt", hand);
	CHECK(book.load(dir + "/hand.txt", error));
	CHECK(book.items().size() == 3);
	CHECK(same(book.items()[0], make("First One", "1.2.3.4:10701", "alice", "pw\\x", 7, 1700000000)));
	CHECK(same(book.items()[1], make("Second", "host", "", "", 0, 0)));
	CHECK(same(book.items()[2], make("", "", "", "", 0, 0)));

	writeFile(dir + "/nokeys.txt", "# only\nname=x\n\nfoo\n");
	CHECK(book.load(dir + "/nokeys.txt", error));
	CHECK(book.items().empty());

	CHECK(mkdir((dir + "/adir").c_str(), 0700) == 0);
	error.clear();
	CHECK(!book.load(dir + "/adir", error));
	CHECK(!error.empty());
}

static mode_t modeOf(const std::string &path)
{
	struct stat st;
	CHECK(stat(path.c_str(), &st) == 0);
	return st.st_mode & 07777;
}

static void saving(const std::string &dir)
{
	std::string error;
	const std::string file = dir + "/mode.txt";
	AddressBook book;
	CHECK(book.load(file, error));
	book.items().push_back(make("n", "host", "l", "p", 1, 2));
	CHECK(book.save(error));
	CHECK(modeOf(file) == 0600);
	CHECK(!exists(file + ".new"));

	writeFile(dir + "/old.txt", "[bookmark]\nname=old\n");
	CHECK(chmod((dir + "/old.txt").c_str(), 0644) == 0);
	CHECK(modeOf(dir + "/old.txt") == 0644);
	AddressBook old;
	CHECK(old.load(dir + "/old.txt", error));
	CHECK(old.items().size() == 1);
	CHECK(old.save(error));
	CHECK(modeOf(dir + "/old.txt") == 0600);
	CHECK(!exists(dir + "/old.txt.new"));

	const std::string deep = dir + "/a/b/book.txt";
	AddressBook nested;
	CHECK(nested.load(deep, error));
	nested.items().push_back(make("deep", "host", "", "", 0, 0));
	CHECK(nested.save(error));
	CHECK(exists(deep));
	CHECK(!exists(deep + ".new"));
	AddressBook check;
	CHECK(check.load(deep, error));
	CHECK(check.items().size() == 1 && check.items()[0].name == "deep");

	writeFile(dir + "/plain", "x");
	AddressBook viaFile;
	error.clear();
	viaFile.load(dir + "/plain/book.txt", error);
	viaFile.items().push_back(make("x", "host", "", "", 0, 0));
	error.clear();
	CHECK(!viaFile.save(error));
	CHECK(!error.empty());
	CHECK(!exists(dir + "/plain/book.txt.new"));
	CHECK(!exists(dir + "/plain/book.txt"));
	AddressBook viaDeep;
	viaDeep.load(dir + "/plain/x/y/book.txt", error);
	error.clear();
	CHECK(!viaDeep.save(error));
	CHECK(!error.empty());
	CHECK(!exists(dir + "/plain/x"));

	AddressBook never;
	error.clear();
	CHECK(!never.save(error));
	CHECK(!error.empty());

	const std::string whole = dir + "/whole.txt";
	AddressBook w;
	CHECK(w.load(whole, error));
	for (int i = 0; i < 3; i++)
		w.items().push_back(make("n" + std::to_string(i), "host", "", "", 0, 0));
	CHECK(w.save(error));
	w.items().resize(1);
	CHECK(w.save(error));
	AddressBook r;
	CHECK(r.load(whole, error));
	CHECK(r.items().size() == 1 && r.items()[0].name == "n0");
	CHECK(!exists(whole + ".new"));
}

static void counting()
{
	AddressBook book;
	book.items().push_back(make("a", "h", "", "", 4294967294u, 5));
	book.items().push_back(make("b", "h", "", "", 0, 0));
	book.connected(1, 1700000000);
	CHECK(book.items()[1].connects == 1 && book.items()[1].lastConnect == 1700000000);
	CHECK(book.items()[0].connects == 4294967294u && book.items()[0].lastConnect == 5);
	book.connected(1, 1700000001);
	CHECK(book.items()[1].connects == 2 && book.items()[1].lastConnect == 1700000001);
	book.connected(0, 4102444800LL);
	CHECK(book.items()[0].connects == 4294967295u && book.items()[0].lastConnect == 4102444800LL);

	book.connected(2, 99);
	book.connected(static_cast<std::size_t>(-1), 99);
	CHECK(book.items().size() == 2);
	CHECK(book.items()[0].connects == 4294967295u && book.items()[0].lastConnect == 4102444800LL);
	CHECK(book.items()[1].connects == 2 && book.items()[1].lastConnect == 1700000001);

	AddressBook none;
	none.connected(0, 1);
	CHECK(none.items().empty());
}

static void options()
{
	ConnectOptions o = marked();
	Bookmark b = make("Bookmark Name", "example.org:10701", "", "pw", 1, 2);
	CHECK(connectOptions(b, "Shown", o));
	CHECK(o.host == "example.org" && o.port == 10701);
	CHECK(o.login == "guest" && o.login == ConnectOptions().login);
	CHECK(o.password == "pw" && o.name == "Shown");

	b.login = "alice";
	b.address = "[::1]";
	o = marked();
	CHECK(connectOptions(b, "", o));
	CHECK(o.host == "::1" && o.port == kDefaultPort);
	CHECK(o.login == "alice" && o.password == "pw" && o.name.empty() && !o.tracker);

	b.tracker = true;
	b.address = "tracker.example.org";
	o = marked();
	CHECK(connectOptions(b, "", o));
	CHECK(o.tracker && o.host == "tracker.example.org" && o.port == kTrackerPort);

	o = marked();
	b.address = "host:0";
	CHECK(!connectOptions(b, "Shown", o));
	CHECK(untouched(o));
	b.address = "";
	CHECK(!connectOptions(b, "Shown", o));
	CHECK(untouched(o));
}

struct EnvSave {
	std::string name;
	bool had;
	std::string value;
	explicit EnvSave(const char *n) : name(n)
	{
		const char *v = std::getenv(n);
		had = v != nullptr;
		if (v)
			value = v;
	}
	~EnvSave()
	{
		if (had)
			setenv(name.c_str(), value.c_str(), 1);
		else
			unsetenv(name.c_str());
	}
};

static bool endsWith(const std::string &s, const std::string &tail)
{
	return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

static void defaultFile()
{
	EnvSave home("HOME");
	EnvSave xdg("XDG_CONFIG_HOME");

	unsetenv("XDG_CONFIG_HOME");
	CHECK(setenv("HOME", "/tmp/openkdx-fake-home", 1) == 0);
	std::string f = defaultAddressBookFile();
	CHECK(f.compare(0, 22, "/tmp/openkdx-fake-home") == 0);
	CHECK(endsWith(f, "address-book.txt"));
	CHECK(f.find("openkdx/") != std::string::npos);

#ifndef __APPLE__
	CHECK(f == "/tmp/openkdx-fake-home/.config/openkdx/address-book.txt");
	CHECK(setenv("XDG_CONFIG_HOME", "/tmp/openkdx-fake-xdg", 1) == 0);
	f = defaultAddressBookFile();
	CHECK(f == "/tmp/openkdx-fake-xdg/openkdx/address-book.txt");
	CHECK(setenv("XDG_CONFIG_HOME", "", 1) == 0);
	f = defaultAddressBookFile();
	CHECK(f == "/tmp/openkdx-fake-home/.config/openkdx/address-book.txt");
	unsetenv("XDG_CONFIG_HOME");
#endif

	unsetenv("HOME");
	unsetenv("XDG_CONFIG_HOME");
	CHECK(defaultAddressBookFile().empty());
	CHECK(setenv("HOME", "", 1) == 0);
	CHECK(defaultAddressBookFile().empty());
}

int main()
{
	char pattern[] = "/tmp/openkdx-book-XXXXXX";
	if (!mkdtemp(pattern)) {
		std::fprintf(stderr, "mkdtemp failed\n");
		return 1;
	}
	gRoot = pattern;
	std::atexit([] { removeTree(gRoot); });

	parseAddresses();
	formatAddresses();
	roundTrip(gRoot);
	loading(gRoot);
	saving(gRoot);
	counting();
	options();
	defaultFile();

	removeTree(gRoot);
	CHECK(!exists(gRoot));
	std::puts("ok");
	return 0;
}
