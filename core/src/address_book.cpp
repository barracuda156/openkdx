#include <kdx/address_book.hpp>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace kdx {
namespace {

constexpr std::size_t kFileMax = 4 * 1024 * 1024;
constexpr char kHeader[] = "[bookmark]";

// One value on one line: a backslash and the line endings are escaped.
std::string escape(const std::string &value)
{
	std::string out;
	for (const char c : value) {
		if (c == '\\')
			out += "\\\\";
		else if (c == '\n')
			out += "\\n";
		else if (c == '\r')
			out += "\\r";
		else
			out += c;
	}
	return out;
}

std::string unescape(const std::string &text)
{
	std::string out;
	for (std::size_t i = 0; i < text.size(); i++) {
		if (text[i] != '\\' || i + 1 == text.size()) {
			out += text[i];
			continue;
		}
		const char next = text[++i];
		out += next == 'n' ? '\n' : next == 'r' ? '\r' : next;
	}
	return out;
}

void set(Bookmark &b, const std::string &key, const std::string &value)
{
	if (key == "name")
		b.name = unescape(value);
	else if (key == "address")
		b.address = unescape(value);
	else if (key == "login")
		b.login = unescape(value);
	else if (key == "password")
		b.password = unescape(value);
	else if (key == "type")
		b.tracker = value == "tracker";
	else if (key == "connects")
		b.connects = static_cast<std::uint32_t>(
		    std::min<unsigned long long>(std::strtoull(value.c_str(), nullptr, 10), 0xFFFFFFFFu));
	else if (key == "last")
		b.lastConnect = static_cast<std::int64_t>(std::strtoll(value.c_str(), nullptr, 10));
}

bool makeFolders(const std::string &file)
{
	for (std::size_t slash = file.find('/', 1); slash != std::string::npos;
	     slash = file.find('/', slash + 1)) {
		const std::string folder = file.substr(0, slash);
		if (mkdir(folder.c_str(), 0700) == -1 && errno != EEXIST)
			return false;
	}
	return true;
}

} // namespace

bool connectOptions(const Bookmark &bookmark, const std::string &name, ConnectOptions &options)
{
	ConnectOptions o;
	o.tracker = bookmark.tracker;
	if (!parseAddress(bookmark.address, o))
		return false;
	if (!bookmark.login.empty())
		o.login = bookmark.login;
	o.password = bookmark.password;
	o.name = name;
	options = o;
	return true;
}

bool AddressBook::load(const std::string &file, std::string &error)
{
	// Until the file has been read, save() must not be able to replace it.
	file_.clear();
	items_.clear();
	std::FILE *f = std::fopen(file.c_str(), "rb");
	if (!f) {
		if (errno == ENOENT) {
			file_ = file;
			return true;
		}
		error = std::string("cannot read the address book: ") + std::strerror(errno);
		return false;
	}
	std::string text;
	char chunk[4096];
	std::size_t n;
	while (text.size() <= kFileMax && (n = std::fread(chunk, 1, sizeof chunk, f)) > 0)
		text.append(chunk, n);
	const int readError = std::ferror(f) ? errno : 0;
	std::fclose(f);
	if (readError || text.size() > kFileMax) {
		error = std::string("cannot read the address book: ") +
		        (readError ? std::strerror(readError) : "the file is too large");
		return false;
	}

	std::size_t start = 0;
	while (start < text.size()) {
		std::size_t end = text.find('\n', start);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(start, end - start);
		start = end + 1;
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.empty() || line[0] == '#')
			continue;
		if (line == kHeader) {
			items_.emplace_back();
			continue;
		}
		const std::size_t equals = line.find('=');
		if (equals == std::string::npos || items_.empty())
			continue;
		set(items_.back(), line.substr(0, equals), line.substr(equals + 1));
	}
	file_ = file;
	return true;
}

bool AddressBook::save(std::string &error) const
{
	if (file_.empty()) {
		error = "the address book has no file";
		return false;
	}
	std::string text = "# openkdx address book\n";
	for (const Bookmark &b : items_) {
		text += '\n';
		text += kHeader;
		text += "\nname=" + escape(b.name);
		text += "\naddress=" + escape(b.address);
		text += "\nlogin=" + escape(b.login);
		text += "\npassword=" + escape(b.password);
		if (b.tracker)
			text += "\ntype=tracker";
		text += "\nconnects=" + std::to_string(b.connects);
		text += "\nlast=" + std::to_string(static_cast<long long>(b.lastConnect));
		text += '\n';
	}

	const std::string temporary = file_ + ".new";
	int fd = -1;
	if (makeFolders(file_))
		fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
	bool ok = fd != -1 && fchmod(fd, 0600) == 0;
	for (std::size_t done = 0; ok && done < text.size();) {
		const ssize_t n = write(fd, text.data() + done, text.size() - done);
		if (n > 0)
			done += static_cast<std::size_t>(n);
		else if (n == 0 || errno != EINTR)
			ok = false;
	}
	if (fd != -1 && close(fd) == -1)
		ok = false;
	if (ok && std::rename(temporary.c_str(), file_.c_str()) != 0)
		ok = false;
	if (!ok) {
		error = std::string("cannot write the address book: ") + std::strerror(errno);
		unlink(temporary.c_str());
	}
	return ok;
}

void AddressBook::connected(std::size_t index, std::int64_t now)
{
	if (index >= items_.size())
		return;
	items_[index].connects++;
	items_[index].lastConnect = now;
}

std::string defaultAddressBookFile()
{
	const char *home = std::getenv("HOME");
#ifdef __APPLE__
	if (!home || !*home)
		return std::string();
	return std::string(home) + "/Library/Application Support/openkdx/address-book.txt";
#else
	const char *config = std::getenv("XDG_CONFIG_HOME");
	if (config && *config)
		return std::string(config) + "/openkdx/address-book.txt";
	if (!home || !*home)
		return std::string();
	return std::string(home) + "/.config/openkdx/address-book.txt";
#endif
}

} // namespace kdx
