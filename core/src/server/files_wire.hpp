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

} // namespace files
} // namespace srv
} // namespace kdx
