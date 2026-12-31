#pragma once

#include "bytes.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

// Payloads of the file messages. Builders return nothing when a name or a
// path does not fit the field that carries its length.

namespace kdx {
namespace proto {

namespace op {
constexpr std::uint32_t kGetFileList = 400;
constexpr std::uint32_t kFileList = 401;
constexpr std::uint32_t kCreateFolder = 402;
constexpr std::uint32_t kCreateAlias = 403;
constexpr std::uint32_t kMoveToTrash = 405;
constexpr std::uint32_t kMove = 407;
constexpr std::uint32_t kGetFileInfo = 409;
constexpr std::uint32_t kFileInfo = 410;
constexpr std::uint32_t kSetFileInfo = 411;
constexpr std::uint32_t kDownload = 412;
constexpr std::uint32_t kDownloadReply = 413;
constexpr std::uint32_t kDownloadData = 414;
constexpr std::uint32_t kUpload = 415;
constexpr std::uint32_t kUploadReady = 416;
constexpr std::uint32_t kUploadData = 417;
constexpr std::uint32_t kUploadDone = 418;
} // namespace op

// Folder and file names from the root down; empty is the root. A name is
// never split: it may hold a slash.
using Names = std::vector<std::string>;

constexpr std::size_t kNameMax = 255;
// An upload goes on from a multiple of this, whatever the 416 says is held.
constexpr std::uint64_t kResumeUnit = 0x1000;
inline constexpr char kDefaultMime[] = "application/octet-stream";

std::optional<Bytes> buildPath(const Names &path);

// 400: nothing at all for the root.
std::optional<Bytes> buildGetFileList(const Names &folder);

struct FileItem {
	std::uint64_t size = 0;
	std::uint64_t created = 0;  // KDX time
	std::uint64_t modified = 0; // KDX time
	std::uint32_t kindWord = 0;
	std::uint32_t folderWord = 0;
	std::uint16_t id = 0;
	std::uint8_t subtype = 0;
	std::string name; // the server's bytes, which need not be UTF-8
	std::string typeTag;
	std::string extra;

	// Seen: 1 a file, 2 and 0x01000002 a folder, 4 an alias to a file, 0x44 an
	// alias to a folder. Anything else even counts as a folder, as before.
	bool isFolder() const { return (kindWord & 0x42) != 0 || (kindWord & 0x05) == 0; }
	bool isAlias() const { return (kindWord & 0x04) != 0; }
};

// One record at off and the distance to the next one.
std::optional<std::pair<FileItem, std::size_t>> parseFileRecord(View payload, std::size_t off);

struct FileList {
	std::uint32_t declared = 0; // what the server said, never trusted
	std::vector<FileItem> items;
	bool clean = true; // false if the records did not end where the payload does
};

// 401.
FileList parseFileList(View payload);

// 410.
std::optional<FileItem> parseFileInfo(View payload);

// 402.
std::optional<Bytes> buildCreateFolder(const Names &parent, const std::string &name);

// 411, which is how an item is renamed. path names the item itself.
std::optional<Bytes> buildRename(const Names &path, const std::string &newName);

// 405: items of one folder.
std::optional<Bytes> buildMoveToTrash(const Names &parent, const Names &names);

// 407 and 403: items of one folder into another.
std::optional<Bytes> buildMove(const Names &destination, const Names &parent, const Names &names);

// 412. path names the file. With plainBody the server undoes the cipher on
// the file data before framing it. Without withFork it is told to skip the
// resource fork.
std::optional<Bytes> buildDownloadRequest(const Names &path, bool plainBody,
                                          bool withFork = false);

struct DownloadReply {
	std::uint64_t size = 0;
	std::uint64_t forkSize = 0; // of the resource fork
	std::uint64_t created = 0;
	std::uint64_t modified = 0;
	std::string name;
	std::string mime;
};

// 413.
std::optional<DownloadReply> parseDownloadReply(View payload);

struct UploadRequest {
	Names folder;
	std::string name;
	std::string mime = kDefaultMime;
	std::string macType;
	std::string macCreator;
	std::uint64_t size = 0;
	std::uint64_t forkSize = 0; // of the resource fork
	std::uint64_t created = 0;  // KDX time
	std::uint64_t modified = 0; // KDX time
};

// 415.
std::optional<Bytes> buildUploadRequest(const UploadRequest &request);

// 416: how many bytes of the file the server already holds.
std::optional<std::uint64_t> parseUploadReady(View payload);

} // namespace proto
} // namespace kdx
