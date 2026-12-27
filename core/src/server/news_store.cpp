#include "server/news_store.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace kdx {
namespace srv {
namespace {

constexpr std::size_t kFileMax = 8 << 20;
constexpr std::size_t kProblemsShown = 10;
constexpr std::uint32_t kStockGroup = 1;
constexpr char kGroupSection[] = "[group]";
constexpr char kMessageSection[] = "[message]";
constexpr char kEnd[] = "[end]";

using Message = proto::NewsMessage;
using Fields = std::vector<std::pair<std::string, std::string>>;

struct Block {
	std::size_t line = 0;
	Fields fields;
};

struct Parsed {
	Fields head; // before the first block
	std::vector<Block> blocks;
};

std::string escape(const std::string &value)
{
	std::string out;
	out.reserve(value.size());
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
	out.reserve(text.size());
	for (std::size_t i = 0; i < text.size(); i++) {
		if (text[i] != '\\' || i + 1 == text.size()) {
			out += text[i];
			continue;
		}
		const char next = text[++i];
		out += next == 'n' ? '\n' : next == 'r' ? '\r' : next;
	}
	return wireText(reinterpret_cast<const std::uint8_t *>(out.data()), out.size());
}

const std::string *field(const Fields &fields, const char *key)
{
	const std::string *found = nullptr;
	for (const auto &f : fields)
		if (f.first == key)
			found = &f.second;
	return found;
}

bool number(const std::string &text, int base, std::uint64_t max, std::uint64_t &out)
{
	if (text.empty() || text.size() > 20)
		return false;
	std::uint64_t value = 0;
	for (const char c : text) {
		int digit;
		if (c >= '0' && c <= '9')
			digit = c - '0';
		else if (base == 16 && c >= 'a' && c <= 'f')
			digit = c - 'a' + 10;
		else if (base == 16 && c >= 'A' && c <= 'F')
			digit = c - 'A' + 10;
		else
			return false;
		if (value > (max - static_cast<std::uint64_t>(digit)) / static_cast<std::uint64_t>(base))
			return false;
		value = value * static_cast<std::uint64_t>(base) + static_cast<std::uint64_t>(digit);
	}
	out = value;
	return true;
}

std::string hex(const std::uint8_t *p, std::size_t n)
{
	static const char digits[] = "0123456789abcdef";
	std::string out;
	for (std::size_t i = 0; i < n; i++) {
		out += digits[p[i] >> 4];
		out += digits[p[i] & 0x0f];
	}
	return out;
}

std::string hex32(std::uint32_t v)
{
	std::uint8_t b[4];
	storeBe32(b, v);
	return hex(b, 4);
}

// Days since 1970-01-01 in the proleptic Gregorian calendar, and back.
std::int64_t daysFromCivil(std::int64_t y, unsigned m, unsigned d)
{
	y -= m <= 2;
	const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
	const unsigned yoe = static_cast<unsigned>(y - era * 400);
	const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
	const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

void civilFromDays(std::int64_t z, std::int64_t &y, unsigned &m, unsigned &d)
{
	z += 719468;
	const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
	const unsigned doe = static_cast<unsigned>(z - era * 146097);
	const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	const unsigned mp = (5 * doy + 2) / 153;
	d = doy - (153 * mp + 2) / 5 + 1;
	m = mp < 10 ? mp + 3 : mp - 9;
	y = static_cast<std::int64_t>(yoe) + era * 400 + (m <= 2);
}

// KDX time as "YYYY-MM-DD HH:MM:SS" UTC, to the second; empty for none.
std::string formatTime(std::uint64_t kdx)
{
	if (kdx == 0)
		return std::string();
	const std::int64_t unix = kdxToUnixSeconds(kdx);
	std::int64_t days = unix / 86400;
	std::int64_t seconds = unix % 86400;
	if (seconds < 0) {
		seconds += 86400;
		days--;
	}
	std::int64_t y;
	unsigned m, d;
	civilFromDays(days, y, m, d);
	if (y < 1900 || y > 9999)
		return std::string();
	const unsigned s = static_cast<unsigned>(seconds);
	char out[32];
	std::snprintf(out, sizeof out, "%04u-%02u-%02u %02u:%02u:%02u", static_cast<unsigned>(y), m, d,
	              s / 3600, s / 60 % 60, s % 60);
	return out;
}

bool parseTime(const std::string &text, std::uint64_t &kdx)
{
	if (text.empty()) {
		kdx = 0;
		return true;
	}
	static const char shape[] = "dddd-dd-dd dd:dd:dd";
	if (text.size() != sizeof shape - 1)
		return false;
	for (std::size_t i = 0; i < text.size(); i++)
		if (shape[i] == 'd' ? text[i] < '0' || text[i] > '9' : text[i] != shape[i])
			return false;
	const auto at = [&](std::size_t off, std::size_t n) {
		unsigned v = 0;
		for (std::size_t i = 0; i < n; i++)
			v = v * 10 + static_cast<unsigned>(text[off + i] - '0');
		return v;
	};
	const unsigned y = at(0, 4), mo = at(5, 2), d = at(8, 2);
	const unsigned h = at(11, 2), mi = at(14, 2), s = at(17, 2);
	if (y < 1900 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 59)
		return false;
	const std::int64_t days = daysFromCivil(y, mo, d);
	kdx = unixSecondsToKdx(days * 86400 + h * 3600 + mi * 60 + s);
	return true;
}

std::uint32_t nextId(std::uint64_t stored, std::uint64_t highest, std::uint32_t first)
{
	const std::uint64_t next = std::max({stored, highest + 1, std::uint64_t{first}});
	return next > 0xffffffffu ? 0 : static_cast<std::uint32_t>(next);
}

std::uint32_t after(std::uint32_t id)
{
	return id == 0xffffffffu ? 0 : id + 1;
}

enum class Read { Done, Missing, Failed };

Read readFile(const std::string &path, std::string &text, std::vector<std::string> &problems)
{
	std::FILE *f = std::fopen(path.c_str(), "rb");
	if (!f) {
		if (errno == ENOENT)
			return Read::Missing;
		problems.push_back("cannot read " + path + ": " + std::strerror(errno));
		return Read::Failed;
	}
	char chunk[4096];
	std::size_t n;
	while (text.size() <= kFileMax && (n = std::fread(chunk, 1, sizeof chunk, f)) > 0)
		text.append(chunk, n);
	const int readError = std::ferror(f) ? errno : 0;
	std::fclose(f);
	if (readError || text.size() > kFileMax) {
		problems.push_back("cannot read " + path + ": " +
		                   (readError ? std::strerror(readError) : "the file is too large"));
		return Read::Failed;
	}
	return Read::Done;
}

Parsed parse(const std::string &text, const char *section, const std::string &path,
             std::vector<std::string> &problems)
{
	Parsed out;
	bool ended = false;
	std::size_t start = 0;
	std::size_t number = 0;
	const auto problem = [&](const std::string &what) {
		problems.push_back(path + ", line " + std::to_string(number) + ": " + what);
	};
	while (start < text.size()) {
		number++;
		const std::size_t end = text.find('\n', start);
		if (end == std::string::npos) {
			problem("cut short");
			break;
		}
		std::string line = text.substr(start, end - start);
		start = end + 1;
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.empty() || line[0] == '#')
			continue;
		if (ended) {
			problem("text after " + std::string(kEnd));
			continue;
		}
		if (line == kEnd) {
			ended = true;
			continue;
		}
		if (line == section) {
			out.blocks.push_back({number, {}});
			continue;
		}
		const std::size_t equals = line.find('=');
		if (equals == std::string::npos) {
			problem("not understood");
			continue;
		}
		Fields &fields = out.blocks.empty() ? out.head : out.blocks.back().fields;
		fields.emplace_back(line.substr(0, equals), unescape(line.substr(equals + 1)));
	}
	if (!ended)
		problems.push_back(path + ": cut short, there is no " + std::string(kEnd));
	return out;
}

bool readGroup(const Block &b, NewsStore::Group &g, const std::string &path,
               std::vector<std::string> &problems)
{
	const auto problem = [&](const std::string &what) {
		problems.push_back(path + ", group at line " + std::to_string(b.line) + ": " + what);
	};
	std::uint64_t value;
	const std::string *id = field(b.fields, "id");
	if (!id || !number(*id, 10, 0xffffffffu, value) || value == 0) {
		problem("no valid id; the group is left out");
		return false;
	}
	const std::string *name = field(b.fields, "name");
	if (!name || !field(b.fields, "read") || !field(b.fields, "post")) {
		problem("it lacks its name or a mask; the group is left out");
		return false;
	}
	g.id = static_cast<std::uint32_t>(value);
	g.name = *name;
	if (const std::string *s = field(b.fields, "description"))
		g.description = *s;
	const std::pair<const char *, std::uint32_t *> masks[] = {{"read", &g.readMask},
	                                                          {"post", &g.postMask}};
	for (const auto &mask : masks) {
		const std::string *s = field(b.fields, mask.first);
		if (number(*s, 16, 0xffffffffu, value)) {
			*mask.second = static_cast<std::uint32_t>(value);
		} else {
			*mask.second = 0;
			problem(std::string("the ") + mask.first + " mask is not valid; only class 0 may now");
		}
	}
	if (const std::string *s = field(b.fields, "archive")) {
		if (number(*s, 10, 0xffff, value))
			g.archiveKb = static_cast<std::uint16_t>(
			    std::min<std::uint64_t>(value, NewsStore::kArchiveMaxKb));
		else
			problem("the archive size is not valid");
	}
	if (const std::string *s = field(b.fields, "extra")) {
		bool ok = s->size() == 2 * g.extra.size();
		for (std::size_t i = 0; ok && i < g.extra.size(); i++) {
			ok = number(s->substr(2 * i, 2), 16, 0xff, value);
			g.extra[i] = static_cast<std::uint8_t>(value);
		}
		if (!ok) {
			g.extra.fill(0);
			problem("the extra bytes are not valid");
		}
	}
	return true;
}

bool readMessage(const Block &b, std::uint32_t group, Message &m, const std::string &path,
                 std::vector<std::string> &problems)
{
	const auto problem = [&](const std::string &what) {
		problems.push_back(path + ", message at line " + std::to_string(b.line) + ": " + what);
	};
	std::uint64_t value;
	const std::string *id = field(b.fields, "id");
	const std::string *body = field(b.fields, "body");
	if (!id || !number(*id, 10, 0xffffffffu, value) || value == 0) {
		problem("no valid id; the message is left out");
		return false;
	}
	if (!body) {
		problem("no body; the message is left out");
		return false;
	}
	m.id = static_cast<std::uint32_t>(value);
	m.groupId = group;
	m.body = *body;
	if (const std::string *s = field(b.fields, "time"))
		if (!parseTime(*s, m.timestamp))
			problem("the time is not valid");
	if (const std::string *s = field(b.fields, "from"))
		m.from = *s;
	if (const std::string *s = field(b.fields, "login"))
		m.login = *s;
	if (const std::string *s = field(b.fields, "title"))
		m.title = *s;
	return true;
}

NewsStore::Group stockGroup()
{
	NewsStore::Group g;
	g.id = kStockGroup;
	g.name = "General News";
	g.extra[0] = 1;
	return g;
}

bool makeFolder(const std::string &folder)
{
	for (std::size_t slash = folder.find('/', 1); slash != std::string::npos;
	     slash = folder.find('/', slash + 1)) {
		const std::string parent = folder.substr(0, slash);
		if (mkdir(parent.c_str(), 0700) == -1 && errno != EEXIST)
			return false;
	}
	return mkdir(folder.c_str(), 0700) == 0 || errno == EEXIST;
}

bool writeFile(const std::string &folder, const std::string &path, const std::string &text,
               std::string &error)
{
	const std::string temporary = path + ".new";
	int fd = -1;
	if (makeFolder(folder))
		fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
	bool ok = fd != -1;
	int problem = ok ? 0 : errno;
	for (std::size_t done = 0; ok && done < text.size();) {
		const ssize_t n = write(fd, text.data() + done, text.size() - done);
		if (n > 0) {
			done += static_cast<std::size_t>(n);
		} else if (n == 0 || errno != EINTR) {
			problem = n == 0 ? EIO : errno;
			ok = false;
		}
	}
	if (ok && fsync(fd) == -1) {
		problem = errno;
		ok = false;
	}
	if (fd != -1 && close(fd) == -1 && ok) {
		problem = errno;
		ok = false;
	}
	if (ok && std::rename(temporary.c_str(), path.c_str()) != 0) {
		problem = errno;
		ok = false;
	}
	if (!ok) {
		error = "cannot write " + path + ": " + std::strerror(problem);
		if (fd != -1)
			unlink(temporary.c_str());
	}
	return ok;
}

} // namespace

NewsStore::NewsStore(const std::string &file) : folder_(file)
{
	while (folder_.size() > 1 && folder_.back() == '/')
		folder_.pop_back();
}

bool NewsStore::load(std::string &error)
{
	loaded_ = true;
	readable_ = true;
	groups_.clear();
	nextGroup_ = kStockGroup + 1;
	std::vector<std::string> problems;

	std::string text;
	const std::string path = groupsFile();
	const Read read = readFile(path, text, problems);
	if (read != Read::Done) {
		readable_ = read == Read::Missing;
		groups_.push_back(stockGroup());
	} else {
		const Parsed parsed = parse(text, kGroupSection, path, problems);
		std::uint64_t stored = 0;
		if (const std::string *s = field(parsed.head, "next-group"))
			if (!number(*s, 10, 0xffffffffu, stored))
				problems.push_back(path + ": next-group is not valid");
		std::uint64_t highest = 0;
		for (const Block &b : parsed.blocks) {
			Group g;
			if (!readGroup(b, g, path, problems))
				continue;
			if (group(g.id)) {
				problems.push_back(path + ", group at line " + std::to_string(b.line) +
				                   ": its id is taken; the group is left out");
				continue;
			}
			highest = std::max<std::uint64_t>(highest, g.id);
			groups_.push_back(std::move(g));
		}
		std::sort(groups_.begin(), groups_.end(),
		          [](const Group &a, const Group &b) { return a.id < b.id; });
		nextGroup_ = nextId(stored, highest, kStockGroup + 1);
	}

	for (Group &g : groups_) {
		text.clear();
		const std::string file = messagesFile(g.id);
		const Read r = readFile(file, text, problems);
		if (r == Read::Failed)
			readable_ = false;
		if (r != Read::Done)
			continue;
		const Parsed parsed = parse(text, kMessageSection, file, problems);
		std::uint64_t stored = 0;
		if (const std::string *s = field(parsed.head, "next-message"))
			if (!number(*s, 10, 0xffffffffu, stored))
				problems.push_back(file + ": next-message is not valid");
		std::uint64_t highest = 0;
		std::uint64_t newest = 0;
		for (const Block &b : parsed.blocks) {
			Message m;
			if (!readMessage(b, g.id, m, file, problems))
				continue;
			const bool taken =
			    std::any_of(g.messages.begin(), g.messages.end(),
			                [&](const Message &old) { return old.id == m.id; });
			if (taken) {
				problems.push_back(file + ", message at line " + std::to_string(b.line) +
				                   ": its id is taken; the message is left out");
				continue;
			}
			highest = std::max<std::uint64_t>(highest, m.id);
			newest = std::max(newest, m.timestamp);
			g.messages.push_back(std::move(m));
		}
		g.nextMessage = nextId(stored, highest, kFirstMessage);
		g.newest = newest;
		if (const std::string *s = field(parsed.head, "newest"))
			if (!parseTime(*s, g.newest))
				problems.push_back(file + ": newest is not valid");
	}

	if (problems.empty())
		return true;
	error.clear();
	for (std::size_t i = 0; i < problems.size() && i < kProblemsShown; i++)
		error += (i ? "; " : "") + problems[i];
	if (problems.size() > kProblemsShown)
		error += "; and " + std::to_string(problems.size() - kProblemsShown) + " more";
	return false;
}

const NewsStore::Group *NewsStore::group(std::uint32_t id) const
{
	for (const Group &g : groups_)
		if (g.id == id)
			return &g;
	return nullptr;
}

const proto::NewsMessage *NewsStore::message(std::uint32_t groupId, std::uint32_t id) const
{
	const Group *g = group(groupId);
	if (!g)
		return nullptr;
	for (const Message &m : g->messages)
		if (m.id == id)
			return &m;
	return nullptr;
}

std::optional<std::uint8_t> NewsStore::classOf(const Session &session) const
{
	if (!classOf_)
		return std::nullopt;
	return classOf_(session);
}

std::string NewsStore::groupsFile() const
{
	return folder_ + "/groups.txt";
}

std::string NewsStore::messagesFile(std::uint32_t group) const
{
	return folder_ + "/group-" + std::to_string(group) + ".txt";
}

bool NewsStore::usable(std::string &error) const
{
	if (!loaded_)
		error = "the news store has not been read";
	else if (!readable_)
		error = "the news store could not be read and is not written over";
	return loaded_ && readable_;
}

bool NewsStore::saveGroups(std::uint32_t nextGroup, const std::vector<const Group *> &list,
                           std::string &error)
{
	std::string text = "# openkdx news: the newsgroups. The messages of group N are in "
	                   "group-N.txt.\n# read and post: account classes, bit 31 for class 0.\n";
	text += "next-group=" + std::to_string(nextGroup) + "\n";
	for (const Group *g : list) {
		text += "\n";
		text += kGroupSection;
		text += "\nid=" + std::to_string(g->id);
		text += "\nname=" + escape(g->name);
		text += "\ndescription=" + escape(g->description);
		text += "\nread=" + hex32(g->readMask);
		text += "\npost=" + hex32(g->postMask);
		text += "\narchive=" + std::to_string(g->archiveKb);
		text += "\nextra=" + hex(g->extra.data(), g->extra.size());
		text += "\n";
	}
	text += "\n";
	text += kEnd;
	text += "\n";
	return writeFile(folder_, groupsFile(), text, error);
}

bool NewsStore::saveMessages(const Group &g, std::uint32_t nextMessage, std::uint64_t newest,
                             std::size_t from, std::size_t omit, const Message *added,
                             std::string &error)
{
	std::string text = "# openkdx news: the messages of group " + std::to_string(g.id) +
	                   ", oldest first. Times are UTC.\n";
	text += "next-message=" + std::to_string(nextMessage) + "\n";
	text += "newest=" + formatTime(newest) + "\n";
	const auto append = [&](const Message &m) {
		text += "\n";
		text += kMessageSection;
		text += "\nid=" + std::to_string(m.id);
		text += "\ntime=" + formatTime(m.timestamp);
		text += "\nfrom=" + escape(m.from);
		text += "\nlogin=" + escape(m.login);
		text += "\ntitle=" + escape(m.title);
		text += "\nbody=" + escape(m.body);
		text += "\n";
	};
	for (std::size_t i = from; i < g.messages.size(); i++)
		if (i != omit)
			append(g.messages[i]);
	if (added)
		append(*added);
	text += "\n";
	text += kEnd;
	text += "\n";
	return writeFile(folder_, messagesFile(g.id), text, error);
}

ErrorCode NewsStore::createGroup(const news::GroupInfo &settings, std::uint32_t &id,
                                 std::string &error)
{
	if (!usable(error))
		return kStoreFailed;
	if (groups_.size() >= kMaxGroups || nextGroup_ == 0)
		return err::kDenied;
	Group g;
	g.id = nextGroup_;
	g.name = settings.name;
	g.description = settings.description;
	g.readMask = settings.readMask;
	g.postMask = settings.postMask;
	g.archiveKb = std::min(settings.archiveKb, kArchiveMaxKb);
	g.extra = settings.extra;
	std::vector<const Group *> list;
	for (const Group &old : groups_)
		list.push_back(&old);
	list.push_back(&g);
	const std::uint32_t next = after(nextGroup_);
	if (!saveGroups(next, list, error))
		return kStoreFailed;
	unlink(messagesFile(g.id).c_str());
	id = g.id;
	groups_.push_back(std::move(g));
	nextGroup_ = next;
	return err::kOk;
}

ErrorCode NewsStore::setGroup(const news::GroupInfo &settings, std::string &error)
{
	if (!usable(error))
		return kStoreFailed;
	auto it = std::find_if(groups_.begin(), groups_.end(),
	                       [&](const Group &g) { return g.id == settings.id; });
	if (it == groups_.end())
		return err::kNoSuch;
	Group edited;
	edited.id = it->id;
	edited.name = settings.name.empty() ? it->name : settings.name;
	edited.description = settings.description;
	edited.readMask = settings.readMask;
	edited.postMask = settings.postMask;
	edited.archiveKb = std::min(settings.archiveKb, kArchiveMaxKb);
	edited.extra = settings.extra;
	std::vector<const Group *> list;
	for (const Group &g : groups_)
		list.push_back(&g == &*it ? &edited : &g);
	if (!saveGroups(nextGroup_, list, error))
		return kStoreFailed;
	it->name = std::move(edited.name);
	it->description = std::move(edited.description);
	it->readMask = edited.readMask;
	it->postMask = edited.postMask;
	it->archiveKb = edited.archiveKb;
	it->extra = edited.extra;
	return err::kOk;
}

ErrorCode NewsStore::deleteGroup(std::uint32_t id, std::string &error)
{
	if (!usable(error))
		return kStoreFailed;
	auto it = std::find_if(groups_.begin(), groups_.end(),
	                       [&](const Group &g) { return g.id == id; });
	if (it == groups_.end())
		return err::kNoSuch;
	std::vector<const Group *> list;
	for (const Group &g : groups_)
		if (&g != &*it)
			list.push_back(&g);
	if (!saveGroups(nextGroup_, list, error))
		return kStoreFailed;
	unlink(messagesFile(id).c_str());
	groups_.erase(it);
	return err::kOk;
}

ErrorCode NewsStore::post(std::uint32_t groupId, proto::NewsMessage &message, std::string &error)
{
	if (!usable(error))
		return kStoreFailed;
	auto it = std::find_if(groups_.begin(), groups_.end(),
	                       [&](const Group &g) { return g.id == groupId; });
	if (it == groups_.end())
		return err::kNoSuch;
	Group &g = *it;
	if (g.nextMessage == 0)
		return err::kDenied;
	message.id = g.nextMessage;
	message.groupId = g.id;

	const std::size_t archive = g.archiveKb == 0 ? kArchiveMaxKb : g.archiveKb;
	const std::size_t budget = archive * 1024;
	std::size_t total = news::recordSize(message);
	for (const Message &m : g.messages)
		total += news::recordSize(m);
	std::size_t drop = 0;
	while (total > budget && drop < g.messages.size())
		total -= news::recordSize(g.messages[drop++]);

	const std::uint32_t next = after(message.id);
	if (!saveMessages(g, next, message.timestamp, drop, std::string::npos, &message, error))
		return kStoreFailed;
	g.messages.erase(g.messages.begin(), g.messages.begin() + static_cast<std::ptrdiff_t>(drop));
	g.messages.push_back(message);
	g.nextMessage = next;
	g.newest = message.timestamp;
	return err::kOk;
}

ErrorCode NewsStore::deleteMessage(std::uint32_t groupId, std::uint32_t id, std::string &error)
{
	if (!usable(error))
		return kStoreFailed;
	auto it = std::find_if(groups_.begin(), groups_.end(),
	                       [&](const Group &g) { return g.id == groupId; });
	if (it == groups_.end())
		return err::kNoSuch;
	Group &g = *it;
	auto m = std::find_if(g.messages.begin(), g.messages.end(),
	                      [&](const Message &old) { return old.id == id; });
	if (m == g.messages.end())
		return err::kNoSuch;
	const std::size_t index = static_cast<std::size_t>(m - g.messages.begin());
	if (!saveMessages(g, g.nextMessage, g.newest, 0, index, nullptr, error))
		return kStoreFailed;
	g.messages.erase(m);
	return err::kOk;
}

} // namespace srv
} // namespace kdx
