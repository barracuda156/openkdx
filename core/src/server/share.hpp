#pragma once

#include "files.hpp"
#include "server/folder_rules.hpp"
#include "server/session.hpp"

#include <cstdint>
#include <string>

// The shared folder on disk. Clients name items by lists of names; nothing
// they send is ever used as a path before it has been checked here.

namespace kdx {
namespace srv {

struct DownloadFile {
	int fd = -1; // open for reading; the caller closes it
	std::uint64_t size = 0;
	std::int64_t created = 0; // Unix times
	std::int64_t modified = 0;
	std::string name; // as the client knows the file
	std::string mime; // the type tag of a 413
};

struct UploadFile {
	int fd = -1;            // open for writing, positioned after held; the caller closes it
	std::uint64_t held = 0; // bytes kept from an earlier attempt
	std::string partial;    // the file being written
	std::string target;     // where it goes when it is whole
};

class Share {
public:
	// Nothing is touched yet.
	Share(const std::string &root, bool followOutsideLinks);

	// False with a sentence in error when the root cannot be shared.
	bool open(std::string &error);

	ErrorCode openDownload(const proto::Names &path, DownloadFile &out);

	// Starts or resumes an upload of name into folder. size is what the
	// client says the whole file has. With replace an item of that name may
	// be overwritten when the upload completes; without it the request is
	// refused. Only one upload at a time writes a given file. Whatever
	// follows, the caller ends with finishUpload() or abandonUpload().
	ErrorCode beginUpload(const proto::Names &folder, const std::string &name, std::uint64_t size,
	                      bool replace, UploadFile &out);
	// The partial file is complete: puts it in place. modified is a Unix
	// time, or 0 to leave the file's own.
	ErrorCode finishUpload(const UploadFile &file, std::int64_t modified);
	// The upload stopped short. The partial file stays for a later attempt.
	void abandonUpload(const UploadFile &file);

	// Everything above is relied on by other code and stays as it is.

	// The shared folder as open() resolved it.
	const std::string &root() const { return root_; }

	// What an account of this class may do in a folder. Rules go by where a
	// path leads, not by how it is spelt. One that does not exist is judged
	// by the deepest folder on it that does, so that asking tells nothing.
	ErrorCode rightsIn(const proto::Names &folder, std::uint8_t classId, Rights &out) const;
	// The same for reading an item: the folder it is named in and, for an
	// alias, the one its target is in must both allow it.
	ErrorCode rightsOver(const proto::Names &item, std::uint8_t classId, Rights &out) const;

	// 400: what a 401 lists, in the order it lists it.
	ErrorCode list(const proto::Names &folder, std::vector<proto::FileItem> &out);
	// 409: the item as a 410 describes it; folderWord holds the number of
	// items in a folder.
	ErrorCode info(const proto::Names &path, proto::FileItem &out);

	// 402.
	ErrorCode createFolder(const proto::Names &parent, const std::string &name);
	// 403, 405 and 407 act on items of one folder. Every item is checked
	// before any is touched; a failure on the way stops the rest.
	ErrorCode createAliases(const proto::Names &destination, const proto::Names &parent,
	                        const proto::Names &names);
	ErrorCode moveToTrash(const proto::Names &parent, const proto::Names &names);
	ErrorCode move(const proto::Names &destination, const proto::Names &parent,
	               const proto::Names &names);
	// 411. path names the item itself.
	ErrorCode rename(const proto::Names &path, const std::string &newName);
	// 421.
	ErrorCode emptyTrash();

private:
	struct Writing {
		std::string partial;
		std::string target;
		std::uint64_t size = 0;
		bool replace = false;
		std::uint64_t device = 0;
		std::uint64_t inode = 0;
	};

	std::vector<Writing>::iterator writing(const std::string &partial);
	bool busy(const std::string &path) const;

	std::string given_;
	std::string root_;
	bool followOutside_ = false;
	bool open_ = false;
	std::vector<Writing> writing_;
};

namespace files {

// What the original server answers a path or a name it cannot use with.
constexpr ErrorCode kBadPath{1, 10};

constexpr std::uint32_t kKindFile = 1;
constexpr std::uint32_t kKindFolder = 2;
constexpr std::uint32_t kKindFileAlias = 4;
constexpr std::uint32_t kKindFolderAlias = 0x44;

constexpr std::uint64_t kFolderSize = 4096;
constexpr std::uint32_t kListFolderWord = 0xffff;
constexpr std::uint8_t kFolderSubtype = 3;

constexpr std::size_t kPathNamesMax = 64;
constexpr std::size_t kPathBytesMax = 4096;
inline constexpr char kTrashFolder[] = ".Trash";

enum class NameKind { Good, Hidden, Bad };
NameKind judgeName(const std::string &name);

// What the original server makes of a file from its name.
struct FileType {
	std::uint8_t code = 0;  // +0x34 of a 401 record
	std::string listingTag; // string 2 of a 401 record
	std::string mime;       // of a 413 and a 410
};
FileType typeOfName(const std::string &name);

// The hidden file an upload of name is written to.
std::string partialName(const std::string &name);

} // namespace files

} // namespace srv
} // namespace kdx
