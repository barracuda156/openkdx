#include "server/files_wire.hpp"

#include <algorithm>
#include <string_view>

namespace kdx {
namespace srv {
namespace files {
namespace {

constexpr std::size_t kNamesMax = 4096;
constexpr std::size_t kRecordHead = 0x38;
constexpr std::size_t kStringMax = 0xff;
constexpr std::size_t kCreateFolderHead = 0x18;
constexpr std::size_t kSetFileInfoHead = 0x34;
constexpr std::uint32_t kSetFileInfoRename = 1;
constexpr std::size_t kDownloadHead = 24;
constexpr std::size_t kDownloadFlagOff = 0x17;
constexpr std::uint8_t kDownloadFlagPlainBody = 0x01;
constexpr std::size_t kDownloadReplyHead = 0x4c;
constexpr std::size_t kUploadHead = 0x4c;
constexpr std::size_t kUploadReadyLen = 24;
// The original server's 410 starts with these; what they mean is not known.
constexpr std::uint32_t kInfoLead[] = {0x39, 0xbf};

// One path block at off; next is where it ends.
bool readNames(View p, std::size_t off, proto::Names &out, std::size_t &next)
{
	out.clear();
	const std::optional<std::uint16_t> count = p.u16(off);
	if (!count || *count > kNamesMax)
		return false;
	std::size_t at = off + 2;
	for (std::size_t i = 0; i < *count; i++) {
		const std::optional<std::uint8_t> len = p.u8(at + 2);
		if (!len)
			return false;
		const std::optional<View> name = p.sub(at + 3, *len);
		if (!name)
			return false;
		out.push_back(wireText(*name));
		at += 3 + *len;
	}
	next = at;
	return true;
}

bool wholeBlock(View p, proto::Names &out)
{
	out.clear();
	if (p.empty())
		return true;
	std::size_t next = 0;
	return readNames(p, 0, out, next) && next == p.size();
}

std::string_view capped(const std::string &s)
{
	return std::string_view(s).substr(0, kStringMax);
}

void record(Writer &w, const proto::FileItem &item)
{
	const std::size_t at = w.size();
	const std::string_view name = capped(item.name), tag = capped(item.typeTag),
	                       extra = capped(item.extra);
	w.zeros(kRecordHead);
	w.setU64(at + 0x00, item.size);
	w.setU64(at + 0x08, item.created);
	w.setU64(at + 0x10, item.modified);
	w.setU32(at + 0x20, item.kindWord);
	w.setU32(at + 0x2c, item.folderWord);
	w.setU16(at + 0x30, item.id);
	w.setU8(at + 0x34, item.subtype);
	w.setU8(at + 0x35, static_cast<std::uint8_t>(name.size()));
	w.setU8(at + 0x36, static_cast<std::uint8_t>(tag.size()));
	w.setU8(at + 0x37, static_cast<std::uint8_t>(extra.size()));
	w.str(name);
	w.str(tag);
	w.str(extra);
}

} // namespace

std::optional<DownloadRequest> parseDownloadRequest(View payload)
{
	if (!payload.has(0, kDownloadHead))
		return std::nullopt;
	DownloadRequest r;
	r.offset = loadBe64(payload.data());
	r.plainBody = (payload.data()[kDownloadFlagOff] & kDownloadFlagPlainBody) != 0;
	const std::optional<View> rest = payload.tail(kDownloadHead);
	if (!rest || !wholeBlock(*rest, r.path))
		return std::nullopt;
	return r;
}

Bytes buildDownloadReply(const DownloadFile &file)
{
	const std::string_view name = capped(file.name), mime = capped(file.mime);
	Writer w(kDownloadReplyHead);
	w.setU64(0x00, file.size);
	w.setU64(0x18, unixSecondsToKdx(file.created));
	w.setU64(0x20, unixSecondsToKdx(file.modified));
	w.setU32(0x30, kKindFile);
	w.setU8(0x48, static_cast<std::uint8_t>(name.size()));
	w.setU8(0x49, static_cast<std::uint8_t>(mime.size()));
	w.str(name);
	w.str(mime);
	return w.take();
}

std::optional<proto::UploadRequest> parseUploadRequest(View payload)
{
	if (!payload.has(0, kUploadHead))
		return std::nullopt;
	const std::uint8_t *p = payload.data();
	proto::UploadRequest r;
	r.size = loadBe64(p);
	r.forkSize = loadBe64(p + 0x08);
	r.created = loadBe64(p + 0x18);
	r.modified = loadBe64(p + 0x20);
	const std::size_t pathLen = loadBe16(p + 0x46);
	std::string *const strings[] = {&r.name, &r.mime, &r.macType, &r.macCreator};
	std::size_t at = kUploadHead;
	for (std::size_t i = 0; i < 4; i++) {
		const std::size_t len = p[0x48 + i];
		const std::optional<View> s = payload.sub(at, len);
		if (!s)
			return std::nullopt;
		*strings[i] = wireText(*s);
		at += len;
	}
	const std::optional<View> block = payload.sub(at, pathLen);
	if (!block || at + pathLen != payload.size() || !wholeBlock(*block, r.folder))
		return std::nullopt;
	return r;
}

Bytes buildUploadReady(std::uint64_t held)
{
	Writer w(kUploadReadyLen);
	w.setU64(0x00, held);
	w.setU64(0x08, ~static_cast<std::uint64_t>(0));
	return w.take();
}

std::optional<proto::Names> parsePath(View payload)
{
	proto::Names path;
	if (!wholeBlock(payload, path))
		return std::nullopt;
	return path;
}

std::optional<CreateFolderRequest> parseCreateFolder(View payload)
{
	if (!payload.has(0, kCreateFolderHead))
		return std::nullopt;
	const std::uint8_t *p = payload.data();
	const std::size_t blockLen = loadBe16(p + 0x14);
	const std::size_t nameLen = p[0x16];
	const std::size_t ownerLen = p[0x17];
	if (kCreateFolderHead + nameLen + blockLen + ownerLen != payload.size())
		return std::nullopt;
	CreateFolderRequest r;
	r.name = wireText(p + kCreateFolderHead, nameLen);
	if (!wholeBlock(View(p + kCreateFolderHead + nameLen, blockLen), r.parent))
		return std::nullopt;
	// Within the upload of a folder the path is that of the new folder itself.
	if (nameLen == 0 && !r.parent.empty()) {
		r.name = r.parent.back();
		r.parent.pop_back();
	}
	return r;
}

std::optional<ItemsRequest> parseItems(View payload)
{
	ItemsRequest r;
	std::size_t off = 0;
	if (!readNames(payload, 0, r.parent, off) || !readNames(payload, off, r.names, off) ||
	    off != payload.size())
		return std::nullopt;
	return r;
}

std::optional<MoveRequest> parseMove(View payload)
{
	MoveRequest r;
	std::size_t off = 0;
	if (!readNames(payload, 0, r.destination, off) || !readNames(payload, off, r.parent, off) ||
	    !readNames(payload, off, r.names, off) || off != payload.size())
		return std::nullopt;
	return r;
}

std::optional<RenameRequest> parseRename(View payload)
{
	if (!payload.has(0, kSetFileInfoHead))
		return std::nullopt;
	const std::uint8_t *p = payload.data();
	const std::size_t blockLen = loadBe16(p + 0x2e);
	const std::size_t nameLen = p[0x31];
	if (loadBe32(p + 0x28) != kSetFileInfoRename ||
	    kSetFileInfoHead + blockLen + nameLen != payload.size())
		return std::nullopt;
	RenameRequest r;
	if (!wholeBlock(View(p + kSetFileInfoHead, blockLen), r.path))
		return std::nullopt;
	r.newName = wireText(p + kSetFileInfoHead + blockLen, nameLen);
	return r;
}

std::size_t listedLength(const proto::FileItem &item)
{
	return round4(kRecordHead + capped(item.name).size() + capped(item.typeTag).size() +
	              capped(item.extra).size());
}

Bytes buildFileList(const std::vector<proto::FileItem> &items)
{
	if (items.empty())
		return Bytes();
	Writer w;
	w.u32(static_cast<std::uint32_t>(items.size()));
	for (const proto::FileItem &item : items) {
		record(w, item);
		while (w.size() % 4)
			w.u8(0);
	}
	return w.take();
}

Bytes buildFileInfo(const proto::FileItem &item)
{
	Writer w;
	for (const std::uint32_t v : kInfoLead)
		w.u32(v);
	record(w, item);
	return w.take();
}

} // namespace files
} // namespace srv
} // namespace kdx
