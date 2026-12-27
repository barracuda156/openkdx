#include "server/accounts.hpp"

#include "bytes.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <initializer_list>
#include <sys/stat.h>
#include <unistd.h>

namespace kdx {
namespace srv {
namespace {

constexpr std::uint64_t kLoginGrain = 60 * 1000; // KDX time counts milliseconds
constexpr std::size_t kFileMax = 4 * 1024 * 1024;
constexpr std::size_t kStockClasses = 12;
constexpr char kMagic[] = "openkdx-accounts 1";
constexpr char kHexDigits[] = "0123456789abcdef";

std::vector<Accounts::Class> stockClasses()
{
	const char *const names[] = {"Administrator", "User", "Guest"};
	const PrivBits bits[] = {acct::kStockAdministrator, acct::kStockUser, acct::kStockGuest};
	std::vector<Accounts::Class> out;
	for (std::size_t id = 0; id < kStockClasses; id++) {
		Accounts::Class c;
		c.id = static_cast<std::uint8_t>(id);
		c.name = id < 3 ? names[id] : "Custom Class " + std::to_string(id - 2);
		c.bits = id < 3 ? bits[id] : acct::kStockGuest;
		out.push_back(c);
	}
	return out;
}

Accounts::Entry stockGuest()
{
	Accounts::Entry e;
	e.account.login = acct::kGuestLogin;
	e.account.realName = "Guest";
	e.account.key = kGuestKey;
	e.account.classId = acct::kGuestClass;
	return e;
}

bool byLogin(const Accounts::Entry &a, const Accounts::Entry &b)
{
	return a.account.login < b.account.login;
}

char foldAscii(char c)
{
	return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool foldEqual(std::string_view a, std::string_view b)
{
	if (a.size() != b.size())
		return false;
	for (std::size_t i = 0; i < a.size(); i++)
		if (foldAscii(a[i]) != foldAscii(b[i]))
			return false;
	return true;
}

std::string hex(const std::uint8_t *p, std::size_t n)
{
	std::string out;
	for (std::size_t i = 0; i < n; i++) {
		out += kHexDigits[p[i] >> 4];
		out += kHexDigits[p[i] & 0x0f];
	}
	return out;
}

int hexValue(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

bool unhex(const std::string &text, std::uint8_t *out, std::size_t n)
{
	if (text.size() != 2 * n)
		return false;
	for (std::size_t i = 0; i < n; i++) {
		const int high = hexValue(text[2 * i]);
		const int low = hexValue(text[2 * i + 1]);
		if (high < 0 || low < 0)
			return false;
		out[i] = static_cast<std::uint8_t>(high << 4 | low);
	}
	return true;
}

bool decimal(const std::string &text, std::uint64_t &out)
{
	if (text.empty() || text.size() > 20)
		return false;
	std::uint64_t v = 0;
	for (const char c : text) {
		if (c < '0' || c > '9')
			return false;
		const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
		if (v > (UINT64_MAX - digit) / 10)
			return false;
		v = v * 10 + digit;
	}
	out = v;
	return true;
}

// One value on one line, readable: only the backslash and control bytes are
// escaped.
std::string escape(const std::string &value)
{
	std::string out;
	for (const char ch : value) {
		const unsigned char c = static_cast<unsigned char>(ch);
		if (c == '\\')
			out += "\\\\";
		else if (c == '\n')
			out += "\\n";
		else if (c == '\r')
			out += "\\r";
		else if (c == '\t')
			out += "\\t";
		else if (c < 0x20 || c == 0x7f) {
			out += "\\x";
			out += kHexDigits[c >> 4];
			out += kHexDigits[c & 0x0f];
		} else
			out += ch;
	}
	return out;
}

bool unescape(const std::string &text, std::string &out)
{
	out.clear();
	for (std::size_t i = 0; i < text.size(); i++) {
		if (text[i] != '\\') {
			out += text[i];
			continue;
		}
		if (++i == text.size())
			return false;
		switch (text[i]) {
		case '\\': out += '\\'; break;
		case 'n': out += '\n'; break;
		case 'r': out += '\r'; break;
		case 't': out += '\t'; break;
		case 'x': {
			std::uint8_t b;
			if (i + 2 >= text.size() || !unhex(text.substr(i + 1, 2), &b, 1))
				return false;
			out += static_cast<char>(b);
			i += 2;
			break;
		}
		default: return false;
		}
	}
	return true;
}

struct Field {
	std::string key;
	std::string value;
	std::size_t line;
};

struct Block {
	bool account = false;
	std::size_t line = 0;
	std::vector<Field> fields;
};

std::string at(const std::string &file, std::size_t line)
{
	return file + ", line " + std::to_string(line) + ": ";
}

// Reads the settings of one [class] or [account] block.
class BlockReader {
public:
	BlockReader(const std::string &file, const Block &block, std::string &error)
	    : file_(file), block_(block), error_(error)
	{
	}

	bool keys(std::initializer_list<const char *> known)
	{
		for (std::size_t i = 0; i < block_.fields.size(); i++) {
			const Field &f = block_.fields[i];
			if (std::none_of(known.begin(), known.end(),
			                 [&](const char *k) { return f.key == k; }))
				return fail(f.line, "\"" + f.key + "\" is not a setting of a " + kind());
			for (std::size_t j = 0; j < i; j++)
				if (block_.fields[j].key == f.key)
					return fail(f.line, f.key + " is given twice");
		}
		return true;
	}

	bool text(const char *key, bool required, std::string &out)
	{
		out.clear();
		const Field *f = find(key, required);
		if (!f)
			return !required;
		if (!unescape(f->value, out))
			return fail(f->line, "a backslash in " + std::string(key) + " starts no escape");
		if (!validUtf8(reinterpret_cast<const std::uint8_t *>(out.data()), out.size()))
			return fail(f->line, std::string(key) + " is not UTF-8 text");
		if (out.size() > acct::kTextMax)
			return fail(f->line, std::string(key) + " is longer than 255 bytes");
		return true;
	}

	bool number(const char *key, bool required, std::uint64_t max, std::uint64_t &out)
	{
		out = 0;
		const Field *f = find(key, required);
		if (!f)
			return !required;
		if (!decimal(f->value, out) || out > max)
			return fail(f->line, std::string(key) + " is not a number up to " +
			                         std::to_string(static_cast<unsigned long long>(max)));
		return true;
	}

	bool bytes(const char *key, std::uint8_t *out, std::size_t n)
	{
		const Field *f = find(key, true);
		if (!f)
			return false;
		if (!unhex(f->value, out, n))
			return fail(f->line, std::string(key) + " is not " + std::to_string(2 * n) +
			                         " hexadecimal digits");
		return true;
	}

	bool fail(std::size_t line, const std::string &what)
	{
		error_ = at(file_, line) + what;
		return false;
	}

private:
	const char *kind() const { return block_.account ? "[account]" : "[class]"; }

	const Field *find(const char *key, bool required)
	{
		for (const Field &f : block_.fields)
			if (f.key == key)
				return &f;
		if (required)
			fail(block_.line, std::string("the ") + kind() + " has no " + key);
		return nullptr;
	}

	const std::string &file_;
	const Block &block_;
	std::string &error_;
};

bool readClass(const std::string &file, const Block &block, Accounts::Class &c, std::string &error)
{
	BlockReader r(file, block, error);
	std::uint64_t id = 0;
	if (!r.keys({"id", "name", "privileges", "modified", "modified-by"}) ||
	    !r.number("id", true, acct::kMaxClasses - 1, id) || !r.text("name", true, c.name) ||
	    !r.bytes("privileges", c.bits.data(), c.bits.size()) ||
	    !r.number("modified", false, UINT64_MAX, c.modified) ||
	    !r.text("modified-by", false, c.modifiedBy))
		return false;
	c.id = static_cast<std::uint8_t>(id);
	return true;
}

bool readAccount(const std::string &file, const Block &block, Accounts::Entry &e,
                 std::string &error)
{
	BlockReader r(file, block, error);
	Account &a = e.account;
	Accounts::Details &d = e.details;
	std::uint64_t classId = 0;
	if (!r.keys({"login", "name", "class", "key", "values", "mask", "comments", "created",
	             "modified", "last-login", "modified-by"}) ||
	    !r.text("login", true, a.login) || !r.text("name", false, a.realName) ||
	    !r.number("class", true, 255, classId) || !r.bytes("key", a.key.data(), a.key.size()) ||
	    !r.bytes("values", a.values.data(), a.values.size()) ||
	    !r.bytes("mask", a.mask.data(), a.mask.size()) || !r.text("comments", false, d.comments) ||
	    !r.number("created", false, UINT64_MAX, d.created) ||
	    !r.number("modified", false, UINT64_MAX, d.modified) ||
	    !r.number("last-login", false, UINT64_MAX, d.lastLogin) ||
	    !r.text("modified-by", false, d.modifiedBy))
		return false;
	if (!acct::validLogin(a.login))
		return r.fail(block.line, "\"" + a.login + "\" is not a login this server accepts");
	a.classId = static_cast<std::uint8_t>(classId);
	return true;
}

struct Parsed {
	std::vector<Accounts::Class> classes;
	std::vector<Accounts::Entry> entries;
};

bool blank(const std::string &line)
{
	return line.find_first_not_of(" \t") == std::string::npos;
}

bool parse(const std::string &file, const std::string &text, Parsed &out, std::string &error)
{
	std::vector<Block> blocks;
	bool magic = false;
	bool ended = false;
	std::size_t number = 0;
	for (std::size_t start = 0; start < text.size();) {
		std::size_t end = text.find('\n', start);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(start, end - start);
		start = end + 1;
		number++;
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (blank(line) || line[0] == '#')
			continue;
		if (ended) {
			error = at(file, number) + "there is more after [end]";
			return false;
		}
		if (!magic) {
			if (line != kMagic) {
				error = at(file, number) + "this is not an openkdx accounts file";
				return false;
			}
			magic = true;
		} else if (line == "[class]" || line == "[account]") {
			blocks.push_back(Block{line == "[account]", number, {}});
		} else if (line == "[end]") {
			ended = true;
		} else {
			const std::size_t equals = line.find('=');
			if (equals == std::string::npos || equals == 0) {
				error = at(file, number) + "this line is neither a [heading] nor a setting=value";
				return false;
			}
			if (blocks.empty()) {
				error = at(file, number) + "a setting comes before the first [class] or [account]";
				return false;
			}
			blocks.back().fields.push_back(
			    Field{line.substr(0, equals), line.substr(equals + 1), number});
		}
	}
	if (!ended) {
		error = file + ": the file ends before its [end] line; it may have been cut short";
		return false;
	}

	Parsed p;
	std::vector<std::size_t> classLines;
	for (const Block &b : blocks) {
		if (b.account) {
			Accounts::Entry e;
			if (!readAccount(file, b, e, error))
				return false;
			for (const Accounts::Entry &other : p.entries)
				if (acct::sameLogin(other.account.login, e.account.login)) {
					error = at(file, b.line) + "the login " + e.account.login +
					        " is given twice";
					return false;
				}
			if (p.entries.size() == acct::kMaxAccounts) {
				error = at(file, b.line) + "more than " +
				        std::to_string(acct::kMaxAccounts) + " accounts";
				return false;
			}
			p.entries.push_back(std::move(e));
		} else {
			Accounts::Class c;
			if (!readClass(file, b, c, error))
				return false;
			for (const Accounts::Class &other : p.classes)
				if (other.id == c.id) {
					error = at(file, b.line) + "class " + std::to_string(c.id) +
					        " is given twice";
					return false;
				}
			p.classes.push_back(std::move(c));
		}
	}
	std::sort(p.classes.begin(), p.classes.end(),
	          [](const Accounts::Class &a, const Accounts::Class &b) { return a.id < b.id; });
	if (p.classes.empty()) {
		error = file + ": there is no [class]";
		return false;
	}
	for (std::size_t i = 0; i < p.classes.size(); i++)
		if (p.classes[i].id != i) {
			error = file + ": there is no class " + std::to_string(i);
			return false;
		}
	for (const Accounts::Entry &e : p.entries)
		if (e.account.classId >= p.classes.size()) {
			error = file + ": the account " + e.account.login + " is of class " +
			        std::to_string(e.account.classId) + ", which there is not";
			return false;
		}
	std::sort(p.entries.begin(), p.entries.end(), byLogin);
	out = std::move(p);
	return true;
}

std::string render(const std::vector<Accounts::Class> &classes,
                   const std::vector<Accounts::Entry> &entries)
{
	const auto number = [](std::uint64_t v) {
		return std::to_string(static_cast<unsigned long long>(v));
	};
	std::string t = "# openkdx accounts. A key opens its account as the password does: keep\n"
	                "# this file private. A running server reads it again when it changes.\n";
	t += kMagic;
	t += '\n';
	for (const Accounts::Class &c : classes) {
		t += "\n[class]\nid=" + number(c.id);
		t += "\nname=" + escape(c.name);
		t += "\nprivileges=" + hex(c.bits.data(), c.bits.size());
		t += "\nmodified=" + number(c.modified);
		t += "\nmodified-by=" + escape(c.modifiedBy);
		t += '\n';
	}
	for (const Accounts::Entry &e : entries) {
		const Account &a = e.account;
		t += "\n[account]\nlogin=" + escape(a.login);
		t += "\nname=" + escape(a.realName);
		t += "\nclass=" + number(a.classId);
		t += "\nkey=" + hex(a.key.data(), a.key.size());
		t += "\nvalues=" + hex(a.values.data(), a.values.size());
		t += "\nmask=" + hex(a.mask.data(), a.mask.size());
		t += "\ncomments=" + escape(e.details.comments);
		t += "\ncreated=" + number(e.details.created);
		t += "\nmodified=" + number(e.details.modified);
		t += "\nlast-login=" + number(e.details.lastLogin);
		t += "\nmodified-by=" + escape(e.details.modifiedBy);
		t += '\n';
	}
	t += "\n[end]\n";
	return t;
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

bool writeWhole(const std::string &file, const std::string &text, struct stat &written,
                std::string &error)
{
	const std::string temporary = file + ".new";
	int fd = -1;
	int failure = 0;
	if (!makeFolders(file)) {
		failure = errno;
	} else {
		unlink(temporary.c_str());
		fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
		if (fd == -1 || fchmod(fd, 0600) != 0)
			failure = errno;
	}
	for (std::size_t done = 0; !failure && done < text.size();) {
		const ssize_t n = write(fd, text.data() + done, text.size() - done);
		if (n > 0)
			done += static_cast<std::size_t>(n);
		else if (n == 0)
			failure = EIO;
		else if (errno != EINTR)
			failure = errno;
	}
	if (!failure && (fsync(fd) != 0 || fstat(fd, &written) != 0))
		failure = errno;
	if (fd != -1 && close(fd) != 0 && !failure)
		failure = errno;
	if (!failure && std::rename(temporary.c_str(), file.c_str()) != 0)
		failure = errno;
	if (failure) {
		if (fd != -1)
			unlink(temporary.c_str());
		error = "cannot write " + file + ": " + std::strerror(failure);
		return false;
	}
	return true;
}

} // namespace

Accounts::Accounts(const std::string &file)
    : file_(file), classes_(stockClasses()), entries_(1, stockGuest())
{
}

bool Accounts::load(std::string &error)
{
	loaded_ = false;
	bool missing = false;
	const Refresh got = read(missing, error);
	if (missing) {
		classes_ = stockClasses();
		entries_.assign(1, stockGuest());
		stamp_ = Stamp();
	}
	loaded_ = missing || got == Refresh::Read;
	return loaded_;
}

// Failed or missing leaves what is held as it was.
Accounts::Refresh Accounts::read(bool &missing, std::string &error)
{
	std::FILE *f = std::fopen(file_.c_str(), "rb");
	if (!f) {
		missing = errno == ENOENT;
		if (!missing)
			error = "cannot read " + file_ + ": " + std::strerror(errno);
		return Refresh::Failed;
	}
	struct stat st {};
	const bool known = fstat(fileno(f), &st) == 0;
	std::string text;
	char chunk[4096];
	std::size_t n;
	while (text.size() <= kFileMax && (n = std::fread(chunk, 1, sizeof chunk, f)) > 0)
		text.append(chunk, n);
	const int readError = std::ferror(f) ? errno : 0;
	std::fclose(f);
	if (readError || text.size() > kFileMax) {
		error = "cannot read " + file_ + ": " +
		        (readError ? std::strerror(readError) : "the file is too large");
		return Refresh::Failed;
	}
	Parsed p;
	if (!parse(file_, text, p, error))
		return Refresh::Failed;
	classes_.swap(p.classes);
	entries_.swap(p.entries);
	stamp_ = known ? stampOf(st) : Stamp();
	return Refresh::Read;
}

Accounts::Stamp Accounts::stampOf(const struct stat &st)
{
	Stamp s;
	s.device = static_cast<std::uint64_t>(st.st_dev);
	s.inode = static_cast<std::uint64_t>(st.st_ino);
	s.size = static_cast<std::int64_t>(st.st_size);
	s.modified = static_cast<std::int64_t>(st.st_mtime);
	return s;
}

Accounts::Refresh Accounts::refresh(std::string &error)
{
	struct stat st {};
	if (!loaded_ || stat(file_.c_str(), &st) != 0)
		return Refresh::Same;
	if (stampOf(st) == stamp_)
		return Refresh::Same;
	bool missing = false;
	const Refresh got = read(missing, error);
	if (got == Refresh::Read)
		generation_++;
	return missing ? Refresh::Same : got;
}

bool Accounts::current(std::string &error)
{
	return refresh(error) != Refresh::Failed;
}

const Account *Accounts::find(std::string_view login) const
{
	const Account *found = nullptr;
	for (const Entry &e : entries_)
		if (!found && acct::sameLogin(e.account.login, login))
			found = &e.account;
	if (!found || acct::isPlaceholderKey(found->key))
		return nullptr;
	return found;
}

PrivBits Accounts::effective(const Account &account) const
{
	const PrivBits none{};
	const PrivBits &ofClass =
	    account.classId < classes_.size() ? classes_[account.classId].bits : none;
	return compose(ofClass, account.values, account.mask);
}

bool Accounts::add(const std::string &login, const std::string &realName,
                   const std::string &password, std::uint8_t classId, std::string &error)
{
	if (realName.size() > acct::kTextMax ||
	    !validUtf8(reinterpret_cast<const std::uint8_t *>(realName.data()), realName.size())) {
		error = "a real name is UTF-8 text of at most 255 bytes";
		return false;
	}
	Account a;
	a.login = login;
	a.realName = realName;
	a.key = masterKey(password);
	a.classId = classId;
	if (classId == acct::kAdministratorClass) {
		set(a.values, priv::kProtectedAccount);
		set(a.values, priv::kLockedAccount);
		a.mask = a.values;
	}
	return create(a, std::string(), std::string(), kdxNow(), error) == Refusal::None;
}

bool Accounts::remove(const std::string &login, std::string &error)
{
	if (!current(error))
		return false;
	const Entry *target = lookup(login);
	if (!target) {
		error = "there is no account " + login;
		return false;
	}
	std::vector<Entry> next = entries_;
	next.erase(next.begin() + (target - entries_.data()));
	return commit(std::move(next), classes_, error);
}

bool Accounts::setPassword(const std::string &login, const std::string &password,
                           std::string &error)
{
	if (!current(error))
		return false;
	const Entry *target = lookup(login);
	if (!target) {
		error = "there is no account " + login;
		return false;
	}
	std::vector<Entry> next = entries_;
	Entry &e = next[static_cast<std::size_t>(target - entries_.data())];
	e.account.key = masterKey(password);
	e.details.modified = kdxNow();
	return commit(std::move(next), classes_, error);
}

std::vector<Account> Accounts::list() const
{
	std::vector<Account> out;
	for (const Entry &e : entries_)
		out.push_back(e.account);
	return out;
}

std::optional<std::uint8_t> Accounts::classByName(std::string_view name) const
{
	for (const Class &c : classes_)
		if (foldEqual(c.name, name))
			return c.id;
	return std::nullopt;
}

std::string Accounts::className(std::uint8_t id) const
{
	return id < classes_.size() ? classes_[id].name : std::string();
}

const Accounts::Entry *Accounts::exact(std::string_view login) const
{
	for (const Entry &e : entries_)
		if (e.account.login == login)
			return &e;
	return nullptr;
}

Accounts::Entry *Accounts::lookup(std::string_view login)
{
	for (Entry &e : entries_)
		if (acct::sameLogin(e.account.login, login))
			return &e;
	return nullptr;
}

Accounts::Refusal Accounts::create(const Account &account, const std::string &comments,
                                   const std::string &by, std::uint64_t now, std::string &error)
{
	if (!current(error))
		return Refusal::Unwritten;
	if (!acct::validLogin(account.login)) {
		error = "\"" + account.login + "\" is not a login: it takes 3 to 31 bytes of text, no "
		        "control character, no ':' and no space at either end";
		return Refusal::Invalid;
	}
	if (lookup(account.login)) {
		error = "the login " + account.login + " is taken";
		return Refusal::Taken;
	}
	if (account.classId >= classes_.size()) {
		error = "there is no class " + std::to_string(account.classId);
		return Refusal::Invalid;
	}
	if (entries_.size() >= acct::kMaxAccounts) {
		error = "the server holds its most accounts, " + std::to_string(acct::kMaxAccounts);
		return Refusal::Full;
	}
	Entry e;
	e.account = account;
	e.account.realName = acct::capText(account.realName);
	e.details.comments = acct::capText(comments);
	e.details.modifiedBy = acct::capText(by);
	e.details.created = now;
	e.details.modified = now;
	std::vector<Entry> next = entries_;
	next.push_back(std::move(e));
	return commit(std::move(next), classes_, error) ? Refusal::None : Refusal::Unwritten;
}

Accounts::Refusal Accounts::modify(const std::string &login, const Change &change,
                                   const std::string &by, std::uint64_t now, std::string &error)
{
	if (!current(error))
		return Refusal::Unwritten;
	const Entry *target = exact(login);
	if (!target) {
		error = "there is no account " + login;
		return Refusal::NoSuch;
	}
	const Account &wanted = change.account;
	if (!acct::validLogin(wanted.login)) {
		error = "\"" + wanted.login + "\" is not a login";
		return Refusal::Invalid;
	}
	if (has(effective(target->account), priv::kLockedAccount)) {
		error = "the account " + login + " may not be changed";
		return Refusal::Denied;
	}
	for (const Entry &e : entries_)
		if (&e != target && acct::sameLogin(e.account.login, wanted.login)) {
			error = "the login " + wanted.login + " is taken";
			return Refusal::Taken;
		}
	if (wanted.classId >= classes_.size()) {
		error = "there is no class " + std::to_string(wanted.classId);
		return Refusal::Invalid;
	}
	std::vector<Entry> next = entries_;
	Entry &e = next[static_cast<std::size_t>(target - entries_.data())];
	const MasterKey key = e.account.key;
	e.account = wanted;
	e.account.realName = acct::capText(wanted.realName);
	if (change.keepKey)
		e.account.key = key;
	e.details.comments = acct::capText(change.comments);
	e.details.modifiedBy = acct::capText(by);
	e.details.modified = now;
	return commit(std::move(next), classes_, error) ? Refusal::None : Refusal::Unwritten;
}

Accounts::Refusal Accounts::erase(const std::string &login, std::string &error)
{
	if (!current(error))
		return Refusal::Unwritten;
	const Entry *target = exact(login);
	if (!target) {
		error = "there is no account " + login;
		return Refusal::NoSuch;
	}
	const PrivBits bits = effective(target->account);
	if (has(bits, priv::kProtectedAccount) || has(bits, priv::kLockedAccount)) {
		error = "the account " + login + " is protected";
		return Refusal::Denied;
	}
	std::vector<Entry> next = entries_;
	next.erase(next.begin() + (target - entries_.data()));
	return commit(std::move(next), classes_, error) ? Refusal::None : Refusal::Unwritten;
}

Accounts::Refusal Accounts::setKey(std::string_view login, const MasterKey &key,
                                   std::uint64_t now, std::string &error)
{
	if (acct::isPlaceholderKey(key)) {
		error = "that is not the key of any password";
		return Refusal::Invalid;
	}
	if (!current(error))
		return Refusal::Unwritten;
	const Entry *target = lookup(login);
	if (!target) {
		error = "there is no account " + std::string(login);
		return Refusal::NoSuch;
	}
	std::vector<Entry> next = entries_;
	Entry &e = next[static_cast<std::size_t>(target - entries_.data())];
	e.account.key = key;
	e.details.modified = now;
	return commit(std::move(next), classes_, error) ? Refusal::None : Refusal::Unwritten;
}

Accounts::Refusal Accounts::setClass(std::uint8_t id, const std::string &name,
                                     const PrivBits &bits, const std::string &by,
                                     std::uint64_t now, std::string &error)
{
	if (!current(error))
		return Refusal::Unwritten;
	if (id >= classes_.size()) {
		error = "there is no class " + std::to_string(id);
		return Refusal::NoSuch;
	}
	std::vector<Class> next = classes_;
	Class &c = next[id];
	if (!name.empty())
		c.name = acct::capText(name);
	c.bits = bits;
	c.modifiedBy = acct::capText(by);
	c.modified = now;
	return commit(entries_, std::move(next), error) ? Refusal::None : Refusal::Unwritten;
}

bool Accounts::noteLogin(std::string_view login, std::uint64_t now, std::string &error)
{
	const bool ok = current(error);
	Entry *e = lookup(login);
	if (!e) {
		error = "there is no account " + std::string(login);
		return false;
	}
	const std::uint64_t last = e->details.lastLogin;
	if (ok && now >= last && now - last < kLoginGrain)
		return true;
	e->details.lastLogin = now;
	return ok && commit(entries_, classes_, error);
}

bool Accounts::commit(std::vector<Entry> entries, std::vector<Class> classes, std::string &error)
{
	if (!loaded_) {
		error = file_ + " has not been read, so it is not written";
		return false;
	}
	std::sort(entries.begin(), entries.end(), byLogin);
	struct stat written {};
	if (!writeWhole(file_, render(classes, entries), written, error))
		return false;
	stamp_ = stampOf(written);
	entries_.swap(entries);
	classes_.swap(classes);
	return true;
}

namespace acct {

bool validLogin(std::string_view login)
{
	if (login.size() < kLoginMin || login.size() > kLoginMax)
		return false;
	if (!validUtf8(reinterpret_cast<const std::uint8_t *>(login.data()), login.size()))
		return false;
	if (login.front() == ' ' || login.back() == ' ')
		return false;
	for (const char ch : login) {
		const unsigned char c = static_cast<unsigned char>(ch);
		if (c < 0x20 || c == 0x7f || c == ':')
			return false;
	}
	return true;
}

bool sameLogin(std::string_view a, std::string_view b)
{
	return foldEqual(a, b);
}

bool isPlaceholderKey(const MasterKey &key)
{
	if (key[0] > 1)
		return false;
	for (std::size_t i = 1; i < key.size(); i++)
		if (key[i] != 0)
			return false;
	return true;
}

std::string capText(std::string text, std::size_t max)
{
	if (text.size() <= max)
		return text;
	std::size_t n = max;
	while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xc0) == 0x80)
		n--;
	text.resize(n);
	return text;
}

} // namespace acct

} // namespace srv
} // namespace kdx
