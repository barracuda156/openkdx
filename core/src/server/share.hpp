#pragma once

#include "files.hpp"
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
};

} // namespace srv
} // namespace kdx
