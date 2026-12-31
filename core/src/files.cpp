#include "files.hpp"

#include <initializer_list>
#include <utility>

namespace kdx {
namespace proto {
namespace {

constexpr std::size_t kComponentsMax = 0xffff;
constexpr std::size_t kBlockMax = 0xffff;
constexpr std::size_t kRecordHead = 0x38;
constexpr std::size_t kInfoPrefix = 8;
constexpr std::size_t kCreateFolderHead = 0x18;
constexpr std::size_t kSetFileInfoHead = 0x34;
constexpr std::uint32_t kSetFileInfoRename = 1;
constexpr std::size_t kDownloadHead = 24;
constexpr std::size_t kDownloadFlagOff = 0x17;
constexpr std::uint8_t kDownloadFlagPlainBody = 0x01;
constexpr std::size_t kDownloadReplyHead = 0x4c;
constexpr std::size_t kUploadHead = 0x4c;
constexpr std::size_t kUploadReadyLen = 24;
constexpr std::uint32_t kKindFile = 1;

bool appendPath(Writer &w, const Names &path)
{
	if (path.size() > kComponentsMax)
		return false;
	for (const std::string &name : path)
		if (name.size() > kNameMax)
			return false;
	w.u16(static_cast<std::uint16_t>(path.size()));
	for (const std::string &name : path) {
		w.u16(0);
		w.u8(static_cast<std::uint8_t>(name.size()));
		w.str(name);
	}
	return true;
}

std::optional<Bytes> buildBlocks(std::initializer_list<const Names *> blocks)
{
	Writer w;
	for (const Names *names : blocks)
		if (!appendPath(w, *names))
			return std::nullopt;
	return w.take();
}

} // namespace

std::optional<Bytes> buildPath(const Names &path)
{
	return buildBlocks({&path});
}

std::optional<Bytes> buildGetFileList(const Names &folder)
{
	if (folder.empty())
		return Bytes();
	return buildPath(folder);
}

std::optional<std::pair<FileItem, std::size_t>> parseFileRecord(View payload, std::size_t off)
{
	const std::optional<View> head = payload.sub(off, kRecordHead);
	if (!head)
		return std::nullopt;
	const std::uint8_t *p = head->data();
	const std::size_t nameLen = p[0x35];
	const std::size_t tagLen = p[0x36];
	const std::size_t extraLen = p[0x37];
	const std::size_t declared = kRecordHead + nameLen + tagLen + extraLen;
	if (!payload.has(off, declared))
		return std::nullopt;

	FileItem item;
	item.size = loadBe64(p);
	item.created = loadBe64(p + 0x08);
	item.modified = loadBe64(p + 0x10);
	item.kindWord = loadBe32(p + 0x20);
	item.folderWord = loadBe32(p + 0x2c);
	item.id = loadBe16(p + 0x30);
	item.subtype = p[0x34];
	const std::uint8_t *s = p + kRecordHead;
	item.name.assign(reinterpret_cast<const char *>(s), nameLen);
	s += nameLen;
	item.typeTag = wireText(s, tagLen);
	s += tagLen;
	item.extra = wireText(s, extraLen);
	return std::make_pair(std::move(item), round4(declared));
}

FileList parseFileList(View payload)
{
	FileList list;
	// The vendor's server answers for an empty folder with no payload at all.
	if (payload.empty())
		return list;
	const std::optional<std::uint32_t> declared = payload.u32(0);
	if (!declared) {
		list.clean = false;
		return list;
	}
	list.declared = *declared;
	std::size_t off = 4;
	bool broken = false;
	while (payload.has(off, kRecordHead)) {
		auto record = parseFileRecord(payload, off);
		if (!record) {
			broken = true;
			break;
		}
		list.items.push_back(std::move(record->first));
		off += record->second;
	}
	if (broken || off != payload.size() ||
	    static_cast<std::uint64_t>(list.items.size()) != list.declared)
		list.clean = false;
	return list;
}

std::optional<FileItem> parseFileInfo(View payload)
{
	// The vendor's server puts eight bytes before the record and no padding
	// after it; kadex sends the record alone, as in a list.
	const std::optional<View> lengths = payload.sub(kInfoPrefix + 0x35, 3);
	if (lengths) {
		const std::uint8_t *n = lengths->data();
		if (kInfoPrefix + kRecordHead + n[0] + n[1] + n[2] == payload.size()) {
			auto record = parseFileRecord(payload, kInfoPrefix);
			if (record)
				return std::move(record->first);
		}
	}
	auto record = parseFileRecord(payload, 0);
	if (!record || (payload.size() != record->second && round4(payload.size()) != record->second))
		return std::nullopt;
	return std::move(record->first);
}

std::optional<Bytes> buildCreateFolder(const Names &parent, const std::string &name)
{
	const std::optional<Bytes> path = buildPath(parent);
	if (!path || path->size() > kBlockMax || name.size() > kNameMax)
		return std::nullopt;
	Writer w(kCreateFolderHead);
	w.setU16(0x14, static_cast<std::uint16_t>(path->size()));
	w.setU8(0x16, static_cast<std::uint8_t>(name.size()));
	w.str(name);
	w.raw(*path);
	return w.take();
}

std::optional<Bytes> buildRename(const Names &path, const std::string &newName)
{
	const std::optional<Bytes> block = buildPath(path);
	if (!block || block->size() > kBlockMax || newName.size() > kNameMax)
		return std::nullopt;
	Writer w(kSetFileInfoHead);
	w.setU32(0x28, kSetFileInfoRename);
	w.setU16(0x2e, static_cast<std::uint16_t>(block->size()));
	w.setU8(0x31, static_cast<std::uint8_t>(newName.size()));
	w.raw(*block);
	w.str(newName);
	return w.take();
}

std::optional<Bytes> buildMoveToTrash(const Names &parent, const Names &names)
{
	return buildBlocks({&parent, &names});
}

std::optional<Bytes> buildMove(const Names &destination, const Names &parent, const Names &names)
{
	return buildBlocks({&destination, &parent, &names});
}

std::optional<Bytes> buildDownloadRequest(const Names &path, bool plainBody, bool withFork)
{
	Writer w(kDownloadHead);
	// Where to start in each fork.
	w.setU64(0x08, withFork ? 0 : ~static_cast<std::uint64_t>(0));
	w.setU8(kDownloadFlagOff, plainBody ? kDownloadFlagPlainBody : 0);
	if (!appendPath(w, path))
		return std::nullopt;
	return w.take();
}

std::optional<DownloadReply> parseDownloadReply(View payload)
{
	if (!payload.has(0, kDownloadReplyHead))
		return std::nullopt;
	const std::uint8_t *p = payload.data();
	const std::size_t nameLen = p[0x48];
	const std::size_t mimeLen = p[0x49];
	if (!payload.has(kDownloadReplyHead, nameLen + mimeLen))
		return std::nullopt;

	DownloadReply r;
	r.size = loadBe64(p);
	r.forkSize = loadBe64(p + 0x08);
	r.created = loadBe64(p + 0x18);
	r.modified = loadBe64(p + 0x20);
	r.name = wireText(p + kDownloadReplyHead, nameLen);
	r.mime = wireText(p + kDownloadReplyHead + nameLen, mimeLen);
	return r;
}

std::optional<Bytes> buildUploadRequest(const UploadRequest &request)
{
	const std::string *const strings[] = {&request.name, &request.mime, &request.macType,
	                                      &request.macCreator};
	for (const std::string *s : strings)
		if (s->size() > kNameMax)
			return std::nullopt;
	const std::optional<Bytes> path = buildPath(request.folder);
	if (!path || path->size() > kBlockMax)
		return std::nullopt;

	Writer w(kUploadHead);
	w.setU64(0x00, request.size);
	w.setU64(0x08, request.forkSize);
	w.setU64(0x18, request.created);
	w.setU64(0x20, request.modified);
	w.setU32(0x30, kKindFile);
	w.setU16(0x46, static_cast<std::uint16_t>(path->size()));
	for (std::size_t i = 0; i < 4; i++)
		w.setU8(0x48 + i, static_cast<std::uint8_t>(strings[i]->size()));
	for (const std::string *s : strings)
		w.str(*s);
	w.raw(*path);
	return w.take();
}

std::optional<std::uint64_t> parseUploadReady(View payload)
{
	if (!payload.has(0, kUploadReadyLen))
		return std::nullopt;
	return payload.u64(0);
}

} // namespace proto
} // namespace kdx
