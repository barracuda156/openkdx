#include "server/share.hpp"

#include "server/accounts.hpp"
#include "sha1.hpp"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/attr.h>
#endif

namespace kdx {
namespace srv {
namespace {

using proto::FileItem;
using proto::Names;
using files::NameKind;

constexpr std::size_t kScanMax = 65536;
constexpr long kEmptyBudget = 20000;
constexpr int kTrashDepthMax = 256;
constexpr int kTrashSpotsMax = 10000;
constexpr char kPartialSuffix[] = ".kdxpart";
constexpr char kRootName[] = "Default";
constexpr char kNoType[] = "data";
constexpr char kFolderType[] = "folder";
constexpr char kFolderAliasType[] = "alias/folder";
constexpr char kExtTypePrefix[] = "exttype/";
constexpr std::size_t kExtMax = 3;
constexpr std::uint8_t kCodeUnknownExt = 0x00;
constexpr std::uint8_t kCodeNoExt = 0x01;

struct KnownType {
	const char *ext;
	std::uint8_t code;
	const char *mime;
};

// The mimes of tif, png, wav, mp3, mpg and mp4 are guesses.
constexpr KnownType kKnownTypes[] = {
    {"txt", 0x10, "text/plain"}, {"c", 0x11, "text/source"},   {"htm", 0x12, "text/html"},
    {"jpg", 0x1f, "image/jpeg"}, {"tif", 0x20, "image/tiff"},  {"png", 0x23, "image/png"},
    {"wav", 0x29, "audio/wav"},  {"mp3", 0x2c, "audio/mpeg"},  {"mpg", 0x33, "video/mpeg"},
    {"mp4", 0x36, "video/mp4"},  {"zip", 0x3d, "archive/zip"}, {"pdf", 0x4b, "app/pdf"},
};

std::string joined(const std::string &folder, const std::string &name)
{
	return folder == "/" ? "/" + name : folder + "/" + name;
}

std::string baseName(const std::string &path)
{
	const std::size_t slash = path.rfind('/');
	return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool under(const std::string &path, const std::string &folder)
{
	const std::string prefix = folder == "/" ? folder : folder + "/";
	return path.compare(0, prefix.size(), prefix) == 0;
}

bool resolved(const std::string &path, std::string &real)
{
	char buf[PATH_MAX];
	if (!::realpath(path.c_str(), buf))
		return false;
	real = buf;
	return true;
}

// The name of the item at path as its volume has it. HFS+ also opens an item
// under names that differ in case or in characters it ignores.
std::string nameOnDisk(const std::string &path, const std::string &given)
{
#ifdef __APPLE__
	struct Answer {
		u_int32_t length;
		attrreference_t name;
		char text[4 * 255 + 4];
	} answer;
	struct attrlist wanted;
	std::memset(&wanted, 0, sizeof wanted);
	std::memset(&answer, 0, sizeof answer);
	wanted.bitmapcount = ATTR_BIT_MAP_COUNT;
	wanted.commonattr = ATTR_CMN_NAME;
	if (::getattrlist(path.c_str(), &wanted, &answer, sizeof answer, FSOPT_NOFOLLOW) == 0 &&
	    answer.name.attr_length > 1) {
		const char *const text =
		    reinterpret_cast<const char *>(&answer.name) + answer.name.attr_dataoffset;
		const char *const end = reinterpret_cast<const char *>(&answer) + sizeof answer;
		if (text >= answer.text && text < end && *text != '\0')
			return std::string(text, std::find(text, end, '\0'));
	}
#else
	(void)path;
#endif
	return given;
}

ErrorCode fromErrno(int e, ErrorCode missing)
{
	switch (e) {
	case ENOENT:
	case ENOTDIR:
	case ELOOP:
	case ENAMETOOLONG:
		return missing;
	case EEXIST:
	case ENOTEMPTY:
		return err::kExists;
	case EINVAL:
		return err::kInvalid;
	default:
		return err::kDenied;
	}
}

std::int64_t createdOf(const struct stat &st)
{
#if defined(__APPLE__) && defined(st_birthtime)
	if (st.st_birthtime > 0)
		return st.st_birthtime;
#endif
	return st.st_mtime;
}

// Blocking reads and writes from here on, and not inherited by children.
void settle(int fd)
{
	const int status = ::fcntl(fd, F_GETFL);
	if (status != -1)
		::fcntl(fd, F_SETFL, status & ~O_NONBLOCK);
	const int flags = ::fcntl(fd, F_GETFD);
	if (flags != -1)
		::fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
}

void stamp(const std::string &path, std::int64_t when)
{
	using Limits = std::numeric_limits<time_t>;
	const std::int64_t lo = static_cast<std::int64_t>(Limits::min());
	const std::int64_t hi = static_cast<std::int64_t>(Limits::max());
	timeval times[2];
	times[0].tv_sec = times[1].tv_sec = static_cast<time_t>(std::min(std::max(when, lo), hi));
	times[0].tv_usec = times[1].tv_usec = 0;
	::utimes(path.c_str(), times);
}

// At most limit bytes of name, not cutting a character in two.
std::string cut(const std::string &name, std::size_t limit)
{
	if (name.size() <= limit)
		return name;
	std::size_t n = limit;
	while (n > 0 && (static_cast<unsigned char>(name[n]) & 0xc0) == 0x80)
		n--;
	return name.substr(0, n);
}

unsigned char lowered(char c)
{
	const unsigned char u = static_cast<unsigned char>(c);
	return u >= 'A' && u <= 'Z' ? static_cast<unsigned char>(u - 'A' + 'a') : u;
}

std::string folded(const std::string &s)
{
	std::string out;
	for (const char c : s)
		out += static_cast<char>(lowered(c));
	return out;
}

bool listedBefore(const FileItem &a, const FileItem &b)
{
	if (a.isFolder() != b.isFolder())
		return a.isFolder();
	const std::size_t n = std::min(a.name.size(), b.name.size());
	for (std::size_t i = 0; i < n; i++) {
		const unsigned char x = lowered(a.name[i]), y = lowered(b.name[i]);
		if (x != y)
			return x < y;
	}
	return a.name.size() != b.name.size() ? a.name.size() < b.name.size() : a.name < b.name;
}

ErrorCode checkPath(const Names &path, ErrorCode missing)
{
	if (path.size() > files::kPathNamesMax)
		return files::kBadPath;
	std::size_t bytes = 0;
	bool hidden = false;
	for (const std::string &name : path) {
		bytes += name.size();
		const NameKind kind = files::judgeName(name);
		if (kind == NameKind::Bad)
			return files::kBadPath;
		hidden |= kind == NameKind::Hidden;
	}
	if (bytes > files::kPathBytesMax)
		return files::kBadPath;
	return hidden ? missing : err::kOk;
}

ErrorCode checkNames(const Names &names)
{
	if (names.empty())
		return files::kBadPath;
	bool hidden = false;
	for (const std::string &name : names) {
		const NameKind kind = files::judgeName(name);
		if (kind == NameKind::Bad)
			return files::kBadPath;
		hidden |= kind == NameKind::Hidden;
	}
	return hidden ? err::kNoItem : err::kOk;
}

// An item in a folder: the entry itself, and what it leads to.
struct Located {
	std::string entry;
	std::string target;
	bool alias = false;
	struct stat own {};
	struct stat st {};
};

class Places {
public:
	Places(const std::string &root, bool follow) : root_(root), follow_(follow) {}

	// A resolved path with each name below the root as the volume has it.
	std::string onDisk(const std::string &real) const
	{
		if (real == root_ || !under(real, root_))
			return real;
		std::string out = root_;
		for (std::size_t at = root_ == "/" ? 1 : root_.size() + 1; at <= real.size();) {
			const std::size_t slash = std::min(real.find('/', at), real.size());
			const std::string name = real.substr(at, slash - at);
			out = joined(out, nameOnDisk(joined(out, name), name));
			at = slash + 1;
		}
		return out;
	}

	const FolderRule &ruleAt(const std::string &real) const
	{
		if (!under(real, root_))
			return kDefaultRule;
		const std::size_t top = root_ == "/" ? 0 : root_.size();
		for (std::string at = real; at.size() > top;) {
			const std::size_t slash = at.rfind('/');
			if (const FolderRule *rule = ruleNamed(at.substr(slash + 1)))
				return *rule;
			at.resize(slash);
		}
		return kDefaultRule;
	}

	// The entry of a folder that name opens; false when there is none that shows.
	bool entry(const std::string &dir, const std::string &name, std::string &out,
	           struct stat &st) const
	{
		out = joined(dir, name);
		if (::lstat(out.c_str(), &st) != 0)
			return false;
		const std::string real = nameOnDisk(out, name);
		out = joined(dir, real);
		return real[0] != '.';
	}

	// Inside the root and hidden nowhere below it, or outside when that is allowed.
	bool reachable(const std::string &real) const
	{
		if (real == root_)
			return true;
		if (!under(real, root_))
			return follow_;
		for (std::size_t at = root_ == "/" ? 1 : root_.size() + 1; at < real.size();) {
			if (real[at] == '.')
				return false;
			const std::size_t slash = real.find('/', at);
			if (slash == std::string::npos)
				break;
			at = slash + 1;
		}
		return true;
	}

	ErrorCode folder(const Names &path, std::string &real, ErrorCode missing) const
	{
		const ErrorCode checked = checkPath(path, missing);
		if (!checked.ok())
			return checked;
		if (path.empty()) {
			real = root_;
			return err::kOk;
		}
		std::string built = root_;
		for (const std::string &name : path)
			built = joined(built, name);
		struct stat st;
		if (!resolved(built, real))
			return missing;
		real = onDisk(real);
		if (!reachable(real) || ::stat(real.c_str(), &st) != 0)
			return missing;
		return S_ISDIR(st.st_mode) ? err::kOk : err::kNotFolder;
	}

	// What a listing would show of entry, or false.
	bool describe(const std::string &entry, Located &out) const
	{
		out.entry = entry;
		if (::lstat(entry.c_str(), &out.own) != 0)
			return false;
		out.alias = S_ISLNK(out.own.st_mode);
		if (out.alias) {
			if (!resolved(entry, out.target))
				return false;
			out.target = onDisk(out.target);
			if (!reachable(out.target) || ::stat(out.target.c_str(), &out.st) != 0)
				return false;
		} else {
			out.target = entry;
			out.st = out.own;
		}
		return S_ISREG(out.st.st_mode) || S_ISDIR(out.st.st_mode);
	}

	ErrorCode item(const Names &path, Located &out, ErrorCode missing) const
	{
		if (path.empty()) {
			out.entry = out.target = root_;
			out.alias = false;
			if (::stat(root_.c_str(), &out.st) != 0)
				return err::kDenied;
			out.own = out.st;
			return err::kOk;
		}
		const ErrorCode checked = checkPath(path, missing);
		if (!checked.ok())
			return checked;
		std::string parent;
		if (!folder(Names(path.begin(), path.end() - 1), parent, missing).ok())
			return missing;
		std::string at;
		struct stat st;
		return entry(parent, path.back(), at, st) && describe(at, out) ? err::kOk : missing;
	}

private:
	const std::string &root_;
	bool follow_;
};

FileItem listed(const std::string &name, const Located &at)
{
	FileItem item;
	item.name = name;
	item.created = unixSecondsToKdx(createdOf(at.st));
	item.modified = unixSecondsToKdx(at.st.st_mtime);
	if (S_ISDIR(at.st.st_mode)) {
		item.size = files::kFolderSize;
		item.kindWord = at.alias ? files::kKindFolderAlias : files::kKindFolder;
		const FolderRule *const named = ruleNamed(baseName(at.target));
		const FolderRule &rule = named ? *named : kDefaultRule;
		item.folderWord = files::kListFolderWord;
		item.subtype = rule.subtype;
		item.id = rule.iconId;
	} else {
		const files::FileType type = files::typeOfName(baseName(at.target));
		item.size = static_cast<std::uint64_t>(at.st.st_size);
		item.kindWord = at.alias ? files::kKindFileAlias : files::kKindFile;
		item.subtype = type.code;
		item.typeTag = type.listingTag;
	}
	return item;
}

FileItem described(const std::string &name, const Located &at, std::uint32_t count)
{
	FileItem item;
	item.name = name;
	item.created = unixSecondsToKdx(createdOf(at.st));
	item.modified = unixSecondsToKdx(at.st.st_mtime);
	if (S_ISDIR(at.st.st_mode)) {
		item.size = files::kFolderSize;
		item.kindWord = at.alias ? files::kKindFolderAlias : files::kKindFolder;
		item.folderWord = count;
		item.typeTag = at.alias ? kFolderAliasType : kFolderType;
	} else {
		item.size = static_cast<std::uint64_t>(at.st.st_size);
		item.kindWord = at.alias ? files::kKindFileAlias : files::kKindFile;
		item.typeTag = files::typeOfName(baseName(at.target)).mime;
	}
	return item;
}

bool scan(const Places &places, const std::string &dir, std::vector<FileItem> &out)
{
	DIR *d = ::opendir(dir.c_str());
	if (!d)
		return false;
	std::size_t seen = 0;
	while (const dirent *e = ::readdir(d)) {
		if (++seen > kScanMax)
			break;
		const std::string name = e->d_name;
		if (files::judgeName(name) != NameKind::Good ||
		    !validUtf8(reinterpret_cast<const std::uint8_t *>(name.data()), name.size()))
			continue;
		Located at;
		if (places.describe(joined(dir, name), at))
			out.push_back(listed(name, at));
	}
	::closedir(d);
	return true;
}

bool freeSpot(const std::string &trash, const std::string &name, std::string &spot)
{
	struct stat st;
	for (int n = 1; n <= kTrashSpotsMax; n++) {
		std::string candidate = name;
		if (n > 1) {
			const std::string suffix = "." + std::to_string(n);
			candidate = cut(name, proto::kNameMax - suffix.size()) + suffix;
		}
		spot = joined(trash, candidate);
		if (::lstat(spot.c_str(), &st) != 0 && errno == ENOENT)
			return true;
	}
	return false;
}

void clearFolder(const std::string &dir, int depth, long &budget)
{
	if (depth > kTrashDepthMax || budget <= 0)
		return;
	DIR *d = ::opendir(dir.c_str());
	if (!d)
		return;
	std::vector<std::string> names;
	while (const dirent *e = ::readdir(d)) {
		if (names.size() >= static_cast<std::size_t>(budget))
			break;
		const std::string name = e->d_name;
		if (name != "." && name != "..")
			names.push_back(name);
	}
	::closedir(d);
	for (const std::string &name : names) {
		if (budget <= 0)
			return;
		const std::string path = joined(dir, name);
		struct stat st;
		if (::lstat(path.c_str(), &st) != 0)
			continue;
		if (S_ISDIR(st.st_mode)) {
			clearFolder(path, depth + 1, budget);
			if (::rmdir(path.c_str()) == 0)
				budget--;
		} else if (::unlink(path.c_str()) == 0) {
			budget--;
		}
	}
}

} // namespace

namespace files {

NameKind judgeName(const std::string &name)
{
	if (name.empty() || name.size() > proto::kNameMax || name == "." || name == "..")
		return NameKind::Bad;
	if (name.find('/') != std::string::npos || name.find('\0') != std::string::npos)
		return NameKind::Bad;
	return name[0] == '.' ? NameKind::Hidden : NameKind::Good;
}

FileType typeOfName(const std::string &name)
{
	FileType type;
	const std::size_t dot = name.rfind('.');
	const std::string ext =
	    dot == std::string::npos || dot == 0 ? std::string() : folded(name.substr(dot + 1));
	if (ext.empty() || ext.size() > kExtMax) {
		type.code = kCodeNoExt;
		type.mime = kNoType;
		return type;
	}
	for (const KnownType &known : kKnownTypes) {
		if (ext == known.ext) {
			type.code = known.code;
			type.mime = known.mime;
			return type;
		}
	}
	type.code = kCodeUnknownExt;
	type.listingTag = kExtTypePrefix + ext + std::string(kExtMax - ext.size(), ' ');
	type.mime = type.listingTag;
	return type;
}

std::string partialName(const std::string &name)
{
	const std::string plain = "." + name + kPartialSuffix;
	if (plain.size() <= proto::kNameMax)
		return plain;
	static const char kHex[] = "0123456789abcdef";
	const Sha1Digest digest =
	    sha1(reinterpret_cast<const std::uint8_t *>(name.data()), name.size());
	std::string out = ".";
	for (const std::uint8_t b : digest) {
		out += kHex[b >> 4];
		out += kHex[b & 15];
	}
	return out + kPartialSuffix;
}

} // namespace files

const FolderRule *ruleNamed(const std::string &folderName)
{
	const std::size_t open = folderName.rfind('[');
	if (open == std::string::npos || folderName.back() != ']')
		return nullptr;
	const std::string tag = folded(folderName.substr(open + 1, folderName.size() - open - 2));
	for (const FolderRule *rule : {&kUploadsRule, &kDropBoxRule})
		if (tag == folded(rule->tag))
			return rule;
	return nullptr;
}

Share::Share(const std::string &root, bool followOutsideLinks)
    : given_(root), followOutside_(followOutsideLinks)
{
}

bool Share::open(std::string &error)
{
	open_ = false;
	if (given_.empty()) {
		error = "No shared folder is set.";
		return false;
	}
	struct stat st;
	if (::stat(given_.c_str(), &st) != 0 && (errno != ENOENT || ::mkdir(given_.c_str(), 0755) != 0)) {
		const int e = errno;
		error = "The shared folder " + given_ + " cannot be opened: " + std::strerror(e) + ".";
		return false;
	}
	std::string real;
	if (!resolved(given_, real)) {
		const int e = errno;
		error = "The shared folder " + given_ + " cannot be resolved: " + std::strerror(e) + ".";
		return false;
	}
	if (::stat(real.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
		error = "The shared folder " + given_ + " is not a folder.";
		return false;
	}
	root_ = real;
	open_ = true;
	return true;
}

std::vector<Share::Writing>::iterator Share::writing(const std::string &partial)
{
	return std::find_if(writing_.begin(), writing_.end(),
	                    [&](const Writing &w) { return w.partial == partial; });
}

bool Share::busy(const std::string &path) const
{
	for (const Writing &w : writing_)
		if (w.partial == path || under(w.partial, path))
			return true;
	return false;
}

ErrorCode Share::openDownload(const Names &path, DownloadFile &out)
{
	if (!open_)
		return err::kDenied;
	Located at;
	const ErrorCode code = Places(root_, followOutside_).item(path, at, err::kNoFile);
	if (!code.ok())
		return code;
	if (!S_ISREG(at.st.st_mode))
		return err::kNotFile;
	const int fd = ::open(at.target.c_str(), O_RDONLY | O_NONBLOCK);
	if (fd < 0)
		return fromErrno(errno, err::kNoFile);
	struct stat st;
	if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
		::close(fd);
		return err::kNoFile;
	}
	settle(fd);
	out.fd = fd;
	out.size = static_cast<std::uint64_t>(st.st_size);
	out.created = createdOf(st);
	out.modified = st.st_mtime;
	out.name = path.back();
	out.mime = files::typeOfName(baseName(at.target)).mime;
	return err::kOk;
}

ErrorCode Share::beginUpload(const Names &folder, const std::string &given, std::uint64_t size,
                             UploadFile &out)
{
	if (!open_)
		return err::kDenied;
	std::string name = given;
	std::replace(name.begin(), name.end(), '/', '-');
	if (files::judgeName(name) != NameKind::Good)
		return err::kBadName;
	std::string dir;
	const ErrorCode code = Places(root_, followOutside_).folder(folder, dir, err::kNoItem);
	if (!code.ok())
		return code;
	const std::string target = joined(dir, name);
	struct stat st;
	if (::lstat(target.c_str(), &st) == 0)
		return err::kExists;
	const std::string partial = joined(dir, files::partialName(name));

	int flags = O_WRONLY | O_CREAT | O_NONBLOCK;
#ifdef O_NOFOLLOW
	flags |= O_NOFOLLOW;
#endif
	const int fd = ::open(partial.c_str(), flags, 0644);
	if (fd < 0)
		return err::kDenied;
	std::uint64_t held = 0;
	bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
	// Compared by the file: two spellings of a name can open the same one.
	if (ok && std::any_of(writing_.begin(), writing_.end(), [&](const Writing &w) {
		    return w.device == static_cast<std::uint64_t>(st.st_dev) &&
		           w.inode == static_cast<std::uint64_t>(st.st_ino);
	    })) {
		::close(fd);
		return err::kExists;
	}
	if (ok) {
		held = static_cast<std::uint64_t>(st.st_size);
		held = held > size ? 0 : held - held % proto::kResumeUnit;
		ok = ::ftruncate(fd, static_cast<off_t>(held)) == 0;
	}
	if (ok)
		ok = ::lseek(fd, static_cast<off_t>(held), SEEK_SET) != static_cast<off_t>(-1);
	if (!ok) {
		::close(fd);
		return err::kDenied;
	}
	settle(fd);
	writing_.push_back({partial, target, size, static_cast<std::uint64_t>(st.st_dev),
	                    static_cast<std::uint64_t>(st.st_ino)});
	out.fd = fd;
	out.held = held;
	out.partial = partial;
	out.target = target;
	return err::kOk;
}

ErrorCode Share::finishUpload(const UploadFile &file, std::int64_t modified)
{
	const auto it = writing(file.partial);
	if (it == writing_.end())
		return err::kInvalid;
	const Writing w = *it;
	writing_.erase(it);
	struct stat st;
	if (::lstat(w.partial.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
		return err::kDenied;
	if (static_cast<std::uint64_t>(st.st_size) != w.size)
		return err::kInvalid;
	if (::lstat(w.target.c_str(), &st) == 0)
		return err::kExists;
	if (modified != 0)
		stamp(w.partial, modified);
	if (::rename(w.partial.c_str(), w.target.c_str()) != 0)
		return fromErrno(errno, err::kNoFolder);
	return err::kOk;
}

void Share::abandonUpload(const UploadFile &file)
{
	const auto it = writing(file.partial);
	if (it != writing_.end())
		writing_.erase(it);
}

ErrorCode Share::rightsIn(const Names &folder, std::uint8_t classId, Rights &out) const
{
	out = 0;
	if (!open_)
		return err::kDenied;
	const ErrorCode checked = checkPath(folder, err::kNoFolder);
	if (!checked.ok())
		return checked;
	if (classId == acct::kAdministratorClass) {
		out = right::kAll;
		return err::kOk;
	}
	const Places places(root_, followOutside_);
	std::string real = root_;
	for (std::size_t depth = folder.size(); depth > 0; depth--) {
		const Names upper(folder.begin(), folder.begin() + static_cast<std::ptrdiff_t>(depth));
		if (places.folder(upper, real, err::kNoFolder).ok())
			break;
		real = root_;
	}
	out = places.ruleAt(real).rights;
	return err::kOk;
}

ErrorCode Share::rightsOver(const Names &item, std::uint8_t classId, Rights &out) const
{
	const ErrorCode code =
	    rightsIn(item.empty() ? item : Names(item.begin(), item.end() - 1), classId, out);
	if (!code.ok() || classId == acct::kAdministratorClass)
		return code;
	const Places places(root_, followOutside_);
	Located at;
	if (places.item(item, at, err::kNoItem).ok() && at.alias) {
		const std::size_t slash = at.target.rfind('/');
		out &= places.ruleAt(at.target.substr(0, slash)).rights;
	}
	return err::kOk;
}

ErrorCode Share::list(const Names &folder, std::vector<FileItem> &out)
{
	out.clear();
	if (!open_)
		return err::kDenied;
	const Places places(root_, followOutside_);
	std::string dir;
	const ErrorCode code = places.folder(folder, dir, err::kNoFolder);
	if (!code.ok())
		return code;
	if (!scan(places, dir, out))
		return err::kDenied;
	std::sort(out.begin(), out.end(), listedBefore);
	return err::kOk;
}

ErrorCode Share::info(const Names &path, FileItem &out)
{
	if (!open_)
		return err::kDenied;
	const Places places(root_, followOutside_);
	Located at;
	const ErrorCode code = places.item(path, at, err::kNoItem);
	if (!code.ok())
		return code;
	std::uint32_t count = 0;
	if (S_ISDIR(at.st.st_mode)) {
		std::vector<FileItem> items;
		scan(places, at.target, items);
		count = static_cast<std::uint32_t>(items.size());
	}
	out = described(path.empty() ? kRootName : path.back(), at, count);
	return err::kOk;
}

ErrorCode Share::createFolder(const Names &parent, const std::string &name)
{
	if (!open_)
		return err::kDenied;
	if (files::judgeName(name) != NameKind::Good)
		return err::kBadName;
	std::string dir;
	const ErrorCode code = Places(root_, followOutside_).folder(parent, dir, err::kNoItem);
	if (!code.ok())
		return code;
	if (::mkdir(joined(dir, name).c_str(), 0755) != 0)
		return fromErrno(errno, err::kNoFolder);
	return err::kOk;
}

ErrorCode Share::createAliases(const Names &destination, const Names &parent, const Names &names)
{
	if (!open_)
		return err::kDenied;
	ErrorCode code = checkNames(names);
	if (!code.ok())
		return code;
	const Places places(root_, followOutside_);
	std::string from, to;
	code = places.folder(parent, from, err::kNoFolder);
	if (code.ok())
		code = places.folder(destination, to, err::kNoFolder);
	if (!code.ok())
		return code;

	std::vector<std::pair<std::string, std::string>> links;
	for (const std::string &name : names) {
		Located at;
		std::string entry, target;
		struct stat st;
		if (!places.entry(from, name, entry, st) || !places.describe(entry, at) ||
		    !resolved(at.entry, target))
			return err::kNoItem;
		std::string spot = joined(to, name);
		if (::lstat(spot.c_str(), &st) == 0)
			spot += " alias";
		if (::lstat(spot.c_str(), &st) == 0)
			return err::kExists;
		links.emplace_back(target, spot);
	}
	for (const auto &link : links)
		if (::symlink(link.first.c_str(), link.second.c_str()) != 0)
			return fromErrno(errno, err::kNoFolder);
	return err::kOk;
}

ErrorCode Share::moveToTrash(const Names &parent, const Names &names)
{
	if (!open_)
		return err::kDenied;
	ErrorCode code = checkNames(names);
	if (!code.ok())
		return code;
	const Places places(root_, followOutside_);
	std::string dir;
	code = places.folder(parent, dir, err::kNoFolder);
	if (!code.ok())
		return code;

	std::vector<std::string> entries;
	struct stat st;
	for (const std::string &name : names) {
		std::string entry;
		if (!places.entry(dir, name, entry, st))
			return err::kNoItem;
		if (busy(entry))
			return err::kDenied;
		entries.push_back(entry);
	}
	const std::string trash = joined(root_, files::kTrashFolder);
	if (::mkdir(trash.c_str(), 0700) != 0 && errno != EEXIST)
		return err::kDenied;
	if (::lstat(trash.c_str(), &st) != 0 || !S_ISDIR(st.st_mode))
		return err::kDenied;
	for (std::size_t i = 0; i < names.size(); i++) {
		std::string spot;
		if (!freeSpot(trash, names[i], spot))
			return err::kDenied;
		if (::rename(entries[i].c_str(), spot.c_str()) != 0)
			return fromErrno(errno, err::kNoItem);
	}
	return err::kOk;
}

ErrorCode Share::move(const Names &destination, const Names &parent, const Names &names)
{
	if (!open_)
		return err::kDenied;
	ErrorCode code = checkNames(names);
	if (!code.ok())
		return code;
	const Places places(root_, followOutside_);
	std::string from, to;
	code = places.folder(parent, from, err::kNoFolder);
	if (code.ok())
		code = places.folder(destination, to, err::kNoFolder);
	if (!code.ok())
		return code;

	std::vector<std::pair<std::string, std::string>> moves;
	for (const std::string &name : names) {
		const std::string spot = joined(to, name);
		std::string entry;
		struct stat st;
		if (!places.entry(from, name, entry, st))
			return err::kNoItem;
		if (S_ISDIR(st.st_mode)) {
			std::string real;
			if (!resolved(entry, real))
				return err::kNoItem;
			real = places.onDisk(real);
			if (to == real || under(to, real))
				return err::kInvalid;
		}
		if (::lstat(spot.c_str(), &st) == 0)
			return err::kExists;
		if (busy(entry))
			return err::kDenied;
		moves.emplace_back(entry, spot);
	}
	for (const auto &m : moves)
		if (::rename(m.first.c_str(), m.second.c_str()) != 0)
			return fromErrno(errno, err::kNoItem);
	return err::kOk;
}

ErrorCode Share::rename(const Names &path, const std::string &newName)
{
	if (!open_)
		return err::kDenied;
	if (path.empty())
		return err::kInvalid;
	ErrorCode code = checkPath(path, err::kNoItem);
	if (!code.ok())
		return code;
	if (files::judgeName(newName) != NameKind::Good)
		return err::kBadName;
	const Places places(root_, followOutside_);
	std::string dir;
	code = places.folder(Names(path.begin(), path.end() - 1), dir, err::kNoItem);
	if (!code.ok())
		return code;
	std::string entry;
	struct stat own, there;
	if (!places.entry(dir, path.back(), entry, own))
		return err::kNoItem;
	if (newName == path.back())
		return err::kOk;
	const std::string spot = joined(dir, newName);
	if (::lstat(spot.c_str(), &there) == 0 &&
	    (there.st_dev != own.st_dev || there.st_ino != own.st_ino))
		return err::kExists;
	if (busy(entry))
		return err::kDenied;
	if (::rename(entry.c_str(), spot.c_str()) != 0)
		return fromErrno(errno, err::kNoItem);
	return err::kOk;
}

ErrorCode Share::emptyTrash()
{
	if (!open_)
		return err::kDenied;
	const std::string trash = joined(root_, files::kTrashFolder);
	struct stat st;
	if (::lstat(trash.c_str(), &st) != 0)
		return err::kOk;
	if (!S_ISDIR(st.st_mode))
		return err::kDenied;
	long budget = kEmptyBudget;
	clearFolder(trash, 0, budget);
	return err::kOk;
}

} // namespace srv
} // namespace kdx
