#pragma once

#include "files.hpp"
#include "server/share.hpp"

#include <optional>

// The file messages as a server reads and writes them.

namespace kdx {
namespace srv {
namespace files {

struct DownloadRequest {
	proto::Names path;
	std::uint64_t offset = 0; // where to start, as asked for
	bool plainBody = false; // flag bit 0: the file's own cipher layer is asked for
};

// 412.
std::optional<DownloadRequest> parseDownloadRequest(View payload);
// 413.
Bytes buildDownloadReply(const DownloadFile &file);
// 415.
std::optional<proto::UploadRequest> parseUploadRequest(View payload);
// 416.
Bytes buildUploadReady(std::uint64_t held);

// Everything above is relied on by other code and stays as it is.

constexpr std::uint32_t kEmptyTrash = 421;

// 400 and 409. Nothing at all is the root.
std::optional<proto::Names> parsePath(View payload);

struct CreateFolderRequest {
	proto::Names parent;
	std::string name;
};
// 402. The owner login it may carry is not kept.
std::optional<CreateFolderRequest> parseCreateFolder(View payload);

struct ItemsRequest {
	proto::Names parent;
	proto::Names names;
};
// 405.
std::optional<ItemsRequest> parseItems(View payload);

struct MoveRequest {
	proto::Names destination;
	proto::Names parent;
	proto::Names names;
};
// 403 and 407.
std::optional<MoveRequest> parseMove(View payload);

struct RenameRequest {
	proto::Names path;
	std::string newName;
};
// 411; only a rename is understood.
std::optional<RenameRequest> parseRename(View payload);

// 401: nothing at all for an empty folder.
Bytes buildFileList(const std::vector<proto::FileItem> &items);
// What one item adds to a 401.
std::size_t listedLength(const proto::FileItem &item);
// 410.
Bytes buildFileInfo(const proto::FileItem &item);

} // namespace files
} // namespace srv
} // namespace kdx
