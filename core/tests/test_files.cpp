#include "files.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace kdx;
using namespace kdx::proto;

namespace {

std::string context;

} // namespace

#define CHECK(cond)                                                                         \
	do {                                                                                \
		if (!(cond)) {                                                              \
			std::fprintf(stderr, "%s:%d: %s%s%s\n", __FILE__, __LINE__, #cond, \
			             context.empty() ? "" : " at ", context.c_str());       \
			std::exit(1);                                                       \
		}                                                                           \
	} while (0)

namespace {

using Fields = std::vector<std::string>;

constexpr std::uint64_t kPythonTime = 0x000003a251fd7b80;
constexpr std::uint64_t kHelloTime = 0x000003a26c7b0d88;

std::vector<Fields> loadVectors()
{
	std::ifstream in(KDX_TEST_DATA "/net-vectors.txt");
	context = "net-vectors.txt";
	CHECK(in.is_open());
	std::vector<Fields> all;
	std::string line;
	while (std::getline(in, line)) {
		if (line.empty() || line[0] == '#')
			continue;
		std::istringstream words(line);
		Fields f;
		for (std::string w; words >> w;)
			f.push_back(w);
		if (!f.empty())
			all.push_back(std::move(f));
	}
	return all;
}

std::vector<Fields> of(const std::string &kind)
{
	static const std::vector<Fields> all = loadVectors();
	std::vector<Fields> out;
	for (const Fields &f : all)
		if (f[0] == kind)
			out.push_back(f);
	context = "vectors of kind " + kind;
	CHECK(!out.empty());
	return out;
}

void at(const Fields &f)
{
	context.clear();
	for (std::size_t i = 0; i < f.size() && i < 3; i++)
		context += (i ? " " : "") + f[i].substr(0, 40);
}

void at(const char *what) { context = what; }

const std::string &field(const Fields &f, std::size_t i)
{
	CHECK(i < f.size());
	return f[i];
}

int hexDigit(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

Bytes unhex(const std::string &s)
{
	Bytes out;
	if (s == "-")
		return out;
	CHECK(s.size() % 2 == 0);
	for (std::size_t i = 0; i < s.size(); i += 2) {
		const int hi = hexDigit(s[i]), lo = hexDigit(s[i + 1]);
		CHECK(hi >= 0 && lo >= 0);
		out.push_back(static_cast<std::uint8_t>(hi << 4 | lo));
	}
	return out;
}

std::string text(const std::string &hex)
{
	const Bytes b = unhex(hex);
	return std::string(b.begin(), b.end());
}

Bytes bytesOf(const std::string &s) { return Bytes(s.begin(), s.end()); }

std::uint64_t num(const std::string &s)
{
	char *end = nullptr;
	const unsigned long long v = std::strtoull(s.c_str(), &end, 10);
	CHECK(!s.empty() && end && *end == '\0');
	return v;
}

Names names(const Fields &f, std::size_t i, std::size_t count)
{
	Names out;
	for (std::size_t k = 0; k < count; k++)
		out.push_back(text(field(f, i + k)));
	return out;
}

Bytes concat(Bytes a, const Bytes &b)
{
	a.insert(a.end(), b.begin(), b.end());
	return a;
}

Bytes downloadHead() { return unhex("0000000000000000ffffffffffffffff0000000000000000"); }

void pathVectors()
{
	bool sawMulti = false;
	for (const Fields &f : of("path")) {
		at(f);
		const std::size_t count = num(field(f, 1));
		if (count == 0)
			CHECK(field(f, 2) == "-");
		const Names comps = names(f, 2, count);
		const Bytes want = unhex(field(f, 2 + std::max<std::size_t>(count, 1)));
		const auto got = buildPath(comps);
		CHECK(got && *got == want);

		const auto list = buildGetFileList(comps);
		CHECK(list && *list == (count ? want : Bytes()));
		const auto down = buildDownloadRequest(comps, false);
		CHECK(down && *down == concat(downloadHead(), want));
		sawMulti |= count > 1;
	}
	CHECK(sawMulti);

	at("pathRefusals");
	CHECK(*buildPath({}) == unhex("0000"));
	CHECK(buildPath({std::string(255, 'a')}));
	CHECK(!buildPath({"ok", std::string(256, 'a')}));
	std::string wide;
	for (int i = 0; i < 200; i++)
		wide += "\xe4\xbd\xa0";
	CHECK(!buildPath({wide}));
	CHECK(!buildPath(Names(0x10000)));
	const auto most = buildPath(Names(0xffff));
	CHECK(most && most->size() == 2 + 3 * 0xffff && loadBe16(most->data()) == 0xffff);
	CHECK(!buildGetFileList({std::string(256, 'a')}));
	CHECK(buildGetFileList({}) && buildGetFileList({})->empty());
	CHECK(*buildGetFileList({"Uploads [UL]"}) == unhex("000100000c55706c6f616473205b554c5d"));
}

void createFolderVectors()
{
	bool sawLongBlock = false;
	for (const Fields &f : of("createfolder")) {
		at(f);
		const std::string name = text(field(f, 1));
		const std::string owner = text(field(f, 2));
		const std::size_t count = num(field(f, 3));
		const Names parent = names(f, 4, count);
		Bytes want = unhex(field(f, 4 + std::max<std::size_t>(count, 1)));
		// Ours never names an owner: drop the login from the reference's bytes.
		CHECK(want.size() >= 0x18 + owner.size() && want[0x17] == owner.size());
		CHECK(Bytes(want.end() - owner.size(), want.end()) == bytesOf(owner));
		want.resize(want.size() - owner.size());
		want[0x17] = 0;
		const auto got = buildCreateFolder(parent, name);
		CHECK(got && *got == want);
		sawLongBlock |= loadBe16(want.data() + 0x14) > 0xff;
	}
	CHECK(sawLongBlock);

	at("createFolderRefusals");
	CHECK(buildCreateFolder({}, std::string(255, 'n')));
	CHECK(!buildCreateFolder({}, std::string(256, 'n')));
	CHECK(!buildCreateFolder({std::string(256, 'p')}, "x"));
	const Names deep(255, std::string(255, 'd'));
	CHECK(!buildCreateFolder(deep, "x"));
	const Names fits(254, std::string(255, 'd'));
	const auto most = buildCreateFolder(fits, "x");
	CHECK(most && loadBe16(most->data() + 0x14) == 2 + 254 * 258);
}

void renameVectors()
{
	for (const Fields &f : of("setfileinfo")) {
		at(f);
		const std::string newName = text(field(f, 1));
		const std::size_t count = num(field(f, 2));
		const Names path = names(f, 3, count);
		const auto got = buildRename(path, newName);
		CHECK(got && *got == unhex(field(f, 3 + count)));
	}
	at("renameRefusals");
	CHECK(!buildRename({"a"}, std::string(256, 'n')));
	CHECK(!buildRename({std::string(256, 'p')}, "x"));
	CHECK(!buildRename(Names(255, std::string(255, 'd')), "x"));
}

void moveVectors()
{
	bool sawSeveral = false;
	for (const Fields &f : of("fsitems")) {
		at(f);
		const std::size_t pcount = num(field(f, 1));
		const Names parent = names(f, 2, pcount);
		const std::size_t i = 2 + std::max<std::size_t>(pcount, 1);
		const std::size_t ncount = num(field(f, i));
		const Names items = names(f, i + 1, ncount);
		const auto got = buildMoveToTrash(parent, items);
		CHECK(got && *got == unhex(field(f, i + 1 + ncount)));
		sawSeveral |= ncount > 1;
	}
	CHECK(sawSeveral);

	for (const Fields &f : of("fsmove")) {
		at(f);
		const std::size_t dcount = num(field(f, 1));
		const Names dest = names(f, 2, dcount);
		const std::size_t i = 2 + std::max<std::size_t>(dcount, 1);
		const std::size_t pcount = num(field(f, i));
		const Names parent = names(f, i + 1, pcount);
		const std::size_t j = i + 1 + std::max<std::size_t>(pcount, 1);
		const std::size_t ncount = num(field(f, j));
		const Names items = names(f, j + 1, ncount);
		const auto got = buildMove(dest, parent, items);
		CHECK(got && *got == unhex(field(f, j + 1 + ncount)));
	}

	at("moveRefusals");
	CHECK(!buildMoveToTrash({std::string(256, 'p')}, {"a"}));
	CHECK(!buildMoveToTrash({"a"}, {"b", std::string(256, 'n')}));
	CHECK(!buildMove({std::string(256, 'd')}, {"a"}, {"b"}));
	CHECK(!buildMove({"d"}, {"a"}, {std::string(256, 'n')}));
}

void uploadVectors()
{
	bool sawLongBlock = false;
	for (const Fields &f : of("uploadrequest")) {
		at(f);
		UploadRequest req;
		req.name = text(field(f, 1));
		req.mime = text(field(f, 2));
		req.macType = text(field(f, 3));
		req.macCreator = text(field(f, 4));
		req.size = num(field(f, 5));
		const std::size_t count = num(field(f, 6));
		req.folder = names(f, 7, count);
		req.created = req.modified = kPythonTime;
		const Bytes want = unhex(field(f, 7 + std::max<std::size_t>(count, 1)));
		const auto got = buildUploadRequest(req);
		CHECK(got && *got == want);
		sawLongBlock |= loadBe16(want.data() + 0x46) > 0xff;
	}
	CHECK(sawLongBlock);

	for (const Fields &f : of("uploadready")) {
		at(f);
		const auto resume = parseUploadReady(unhex(field(f, 2)));
		CHECK(resume && *resume == num(field(f, 1)));
	}

	at("uploadRequest");
	UploadRequest req;
	req.folder = {"Uploads [UL]"};
	req.name = "hello.txt";
	req.size = 40;
	req.created = req.modified = kPythonTime;
	const auto body = buildUploadRequest(req);
	CHECK(body && body->size() == 126);
	CHECK(*body == unhex("0000000000000028000000000000000000000000000000000000"
	                     "03a251fd7b80000003a251fd7b800000000000000000000000010000000000"
	                     "0000000000000000000000000000110918000068656c6c6f2e747874617070"
	                     "6c69636174696f6e2f6f637465742d73747265616d"
	                     "000100000c55706c6f616473205b554c5d"));

	req.size = 5ULL << 32 | 7;
	CHECK(loadBe64(buildUploadRequest(req)->data()) == (5ULL << 32 | 7));
	req.folder.clear();
	CHECK(buildUploadRequest(req)->size() == 0x4c + 9 + 24 + 2);

	const std::string tooLong(256, 'a');
	UploadRequest bad = req;
	bad.name = tooLong;
	CHECK(!buildUploadRequest(bad));
	bad = req;
	bad.mime = tooLong;
	CHECK(!buildUploadRequest(bad));
	bad = req;
	bad.macType = tooLong;
	CHECK(!buildUploadRequest(bad));
	bad = req;
	bad.macCreator = tooLong;
	CHECK(!buildUploadRequest(bad));
	bad = req;
	bad.folder.assign(255, std::string(255, 'd'));
	CHECK(!buildUploadRequest(bad));
	bad.folder.assign(254, std::string(255, 'd'));
	CHECK(buildUploadRequest(bad));

	at("uploadReady");
	const Bytes live = unhex("0000000000018000ffffffffffffffff0000000000000000");
	CHECK(parseUploadReady(live) == std::uint64_t(98304));
	CHECK(!parseUploadReady(View(live.data(), 23)));
	CHECK(!parseUploadReady(Bytes()));
}

void downloadRequest()
{
	at("downloadRequest");
	const Names path = {"Uploads [UL]", "hello.txt"};
	const auto req = buildDownloadRequest(path, false);
	CHECK(req && *req == unhex("0000000000000000ffffffffffffffff0000000000000000"
	                           "000200000c55706c6f616473205b554c5d00000968656c6c6f2e747874"));
	const auto plain = buildDownloadRequest(path, true);
	CHECK(plain && plain->size() == req->size() && (*plain)[0x17] == 1);
	Bytes back = *plain;
	back[0x17] = 0;
	CHECK(back == *req);
	CHECK(*buildDownloadRequest({}, false) == concat(downloadHead(), unhex("0000")));
	CHECK(!buildDownloadRequest({std::string(256, 'f')}, false));
}

Bytes downloadReply(std::uint64_t size, const std::string &name, const std::string &mime,
                    std::uint64_t created, std::uint64_t modified)
{
	Writer w(0x4c);
	w.setU64(0x00, size);
	w.setU64(0x18, created);
	w.setU64(0x20, modified);
	w.setU32(0x30, 1);
	w.setU8(0x48, static_cast<std::uint8_t>(name.size()));
	w.setU8(0x49, static_cast<std::uint8_t>(mime.size()));
	w.str(name);
	w.str(mime);
	return w.take();
}

void downloadReplies()
{
	at("downloadReplies");
	const Bytes hello = downloadReply(40, "hello.txt", "text/plain", kHelloTime, kHelloTime);
	CHECK(hello.size() == 95);
	auto r = parseDownloadReply(hello);
	CHECK(r && r->size == 40 && r->name == "hello.txt" && r->mime == "text/plain");
	CHECK(r->created == kHelloTime && r->modified == kHelloTime);

	r = parseDownloadReply(downloadReply(40, "caf\xc3\xa9.txt", "text/plain", 0, 0));
	CHECK(r && r->name == "caf\xc3\xa9.txt" && r->mime == "text/plain");
	const std::string cjk = "\xe4\xbd\xa0\xe5\xa5\xbd.bin";
	r = parseDownloadReply(downloadReply(7, cjk, kDefaultMime, 0, 0));
	CHECK(r && r->name == cjk && r->mime == kDefaultMime);
	r = parseDownloadReply(downloadReply(5ULL << 30, "hello.txt", "text/plain", 0, 0));
	CHECK(r && r->size == 5ULL << 30);
	r = parseDownloadReply(downloadReply(3, "a.txt", "", 0, 0));
	CHECK(r && r->name == "a.txt" && r->mime.empty());
	r = parseDownloadReply(downloadReply(3, "\xe9t\xe9", "", 0, 0));
	CHECK(r && r->name == "\xc3\xa9t\xc3\xa9");

	for (std::size_t n = 0; n < hello.size(); n++)
		CHECK(!parseDownloadReply(View(hello.data(), n)));
	CHECK(!parseDownloadReply(Bytes(0x4b, 0)));
	CHECK(parseDownloadReply(Bytes(0x4c, 0)));
	Bytes lens(0x4c, 0);
	lens[0x48] = 0xff;
	lens[0x49] = 0xff;
	CHECK(!parseDownloadReply(lens));
	const auto padded = parseDownloadReply(concat(hello, Bytes(4, 0)));
	CHECK(padded && padded->name == "hello.txt" && padded->mime == "text/plain");
}

FileItem item(std::uint64_t size, std::uint32_t kind, std::uint32_t folderWord, std::uint16_t id,
              std::uint8_t subtype, const std::string &name)
{
	FileItem i;
	i.size = size;
	i.kindWord = kind;
	i.folderWord = folderWord;
	i.id = id;
	i.subtype = subtype;
	i.name = name;
	return i;
}

Bytes fileRecord(const FileItem &i, std::uint8_t pad)
{
	Writer w(0x38);
	w.setU64(0x00, i.size);
	w.setU64(0x08, i.created);
	w.setU64(0x10, i.modified);
	w.setU32(0x20, i.kindWord);
	w.setU32(0x2c, i.folderWord);
	w.setU16(0x30, i.id);
	w.setU8(0x34, i.subtype);
	w.setU8(0x35, static_cast<std::uint8_t>(i.name.size()));
	w.setU8(0x36, static_cast<std::uint8_t>(i.typeTag.size()));
	w.setU8(0x37, static_cast<std::uint8_t>(i.extra.size()));
	w.str(i.name);
	w.str(i.typeTag);
	w.str(i.extra);
	while (w.size() % 4)
		w.u8(pad);
	return w.take();
}

bool sameItem(const FileItem &a, const FileItem &b)
{
	return a.size == b.size && a.created == b.created && a.modified == b.modified &&
	       a.kindWord == b.kindWord && a.folderWord == b.folderWord && a.id == b.id &&
	       a.subtype == b.subtype && a.name == b.name && a.typeTag == b.typeTag &&
	       a.extra == b.extra;
}

std::vector<FileItem> listing()
{
	std::vector<FileItem> items = {
	    item(4096, 0x01000002, 0xffff, 0x2b, 5, "Uploads [UL]"),
	    item(4096, 0x01000002, 0xffff, 0x2c, 4, "Admin Dropbox [DB]"),
	    item(4096, 2, 0xffff, 0, 3, "Plain Folder"),
	    item(40, 1, 0, 0, 0x10, "hello.txt"),
	};
	items[3].created = items[3].modified = kHelloTime;
	return items;
}

Bytes listPayload(std::uint32_t count, const std::vector<FileItem> &items)
{
	Writer w;
	w.u32(count);
	std::uint8_t pad = 0x7b;
	for (const FileItem &i : items)
		w.raw(fileRecord(i, pad++));
	return w.take();
}

void fileLists()
{
	at("fileLists");
	const std::vector<FileItem> items = listing();
	const Bytes payload = listPayload(4, items);
	CHECK(payload.size() == 284);

	FileList list = parseFileList(payload);
	CHECK(list.clean && list.declared == 4 && list.items.size() == 4);
	for (std::size_t i = 0; i < 4; i++)
		CHECK(sameItem(list.items[i], items[i]));
	CHECK(list.items[0].isFolder() && list.items[2].isFolder() && !list.items[3].isFolder());

	std::vector<std::size_t> strides;
	for (std::size_t off = 4; off < payload.size();) {
		const auto r = parseFileRecord(payload, off);
		CHECK(r);
		strides.push_back(r->second);
		off += r->second;
	}
	CHECK(strides == std::vector<std::size_t>({0x44, 0x4c, 0x44, 0x44}));

	FileItem tagged = item(5ULL << 32, 1, 0, 0, 0, "blob.bin");
	tagged.typeTag = "exttype/bin";
	tagged.extra = "x";
	FileItem odd = item(4096, 0x44, 0xffff, 0, 3, "\xe9t\xe9");
	const Bytes two = listPayload(2, {tagged, odd});
	list = parseFileList(two);
	CHECK(list.clean && list.items.size() == 2);
	CHECK(sameItem(list.items[0], tagged) && !list.items[0].isFolder());
	CHECK(list.items[1].name == "\xc3\xa9t\xc3\xa9" && list.items[1].isFolder());

	FileItem folder = item(4096, 2, 0xffff, 0, 3, "Plain Folder");
	folder.typeTag = "folder";
	auto info = parseFileInfo(fileRecord(folder, 0));
	CHECK(info && sameItem(*info, folder));
	const Bytes infoBytes = fileRecord(tagged, 0);
	info = parseFileInfo(infoBytes);
	CHECK(info && info->typeTag == "exttype/bin" && info->size == 5ULL << 32);
	CHECK(!parseFileInfo(View(infoBytes.data(), 0x38 + 8 + 11)));
	CHECK(parseFileInfo(View(infoBytes.data(), 0x38 + 8 + 11 + 1)));
}

// Answers to 409 as two servers sent them for the same kinds of item.
void fileInfoFromServers()
{
	at("fileInfoFromServers");
	struct Case {
		const char *hex;
		const char *name;
		const char *type;
		bool folder;
		std::uint64_t size;
	};
	const Case cases[] = {
	    // The vendor's server 1.620: the volume, two folders, a file.
	    {"00000039000000bf0000000000001000000003a50460b998000003a50460b998"
	     "0000000000000000000000020000000000000000000000040000000000070600"
	     "44656661756c74666f6c646572",
	     "Default", "folder", true, 4096},
	    {"00000039000000bf0000000000001000000003a5047e6358000003a5047e6358"
	     "00000000000000000000000200000000000000000000000200000000000c0600"
	     "55706c6f616473205b554c5d666f6c646572",
	     "Uploads [UL]", "folder", true, 4096},
	    {"00000039000000bf0000000000001000000003a50464b908000003a50464b908"
	     "0000000000000000000000020000000000000000000000060000000000050600"
	     "66696c6573666f6c646572",
	     "files", "folder", true, 4096},
	    {"00000039000000bf0000000000000028000003a50460b998000003a50460b998"
	     "0000000000000000000000010000000000000000000000000000000000090a00"
	     "68656c6c6f2e747874746578742f706c61696e",
	     "hello.txt", "text/plain", false, 40},
	    // The same server: aliases to a file and to a folder.
	    {"00000039000000bf0000000000000028000003a50460b998000003a50460b998"
	     "0000000000000000000000040000000000000000000000000000000000090a00"
	     "68656c6c6f2e747874746578742f706c61696e",
	     "hello.txt", "text/plain", false, 40},
	    {"00000039000000bf0000000000001000000003a50465ca78000003a50465ca78"
	     "0000000000000000000000440000000000000000000000030000000000030c00"
	     "737562616c6961732f666f6c646572",
	     "sub", "alias/folder", true, 4096},
	    // kadexd: a folder and a file.
	    {"0000000000001000000003a504d99318000003a504d997000000000000000000"
	     "0000000200000000000000000000ffff0000000003090600646f776e6c6f6164"
	     "73666f6c64657200",
	     "downloads", "folder", true, 4096},
	    {"0000000000004800000003a504d99700000003a504d997000000000000000000"
	     "0000000100000000000000000000000000000000100a0c00696e6465782e6874"
	     "6d6c657874747970652f68746d6c0000",
	     "index.html", "exttype/html", false, 0x4800},
	};
	for (const Case &c : cases) {
		const Bytes payload = unhex(c.hex);
		const auto info = parseFileInfo(payload);
		CHECK(info);
		if (!info)
			continue;
		CHECK(info->name == c.name && info->typeTag == c.type);
		CHECK(info->isFolder() == c.folder && info->size == c.size);
		CHECK(info->isAlias() == (info->kindWord == 4 || info->kindWord == 0x44));
		CHECK(info->created >= 0x000003a50460b998ULL && info->modified >= info->created);
		// Cut short, neither reading holds.
		CHECK(!parseFileInfo(View(payload.data(), payload.size() - 8)));
	}
}

void fileListRefusals()
{
	at("fileListRefusals");
	Bytes overrun(0x38 + 2, 0);
	overrun[0x35] = 255;
	overrun[0x38] = 'A';
	overrun[0x39] = 'B';
	CHECK(!parseFileRecord(overrun, 0));
	CHECK(!parseFileInfo(overrun));
	CHECK(!parseFileRecord(overrun, SIZE_MAX));
	CHECK(!parseFileRecord(overrun, SIZE_MAX - 0x37));
	CHECK(!parseFileRecord(overrun, overrun.size()));

	FileList list = parseFileList(unhex("ffffffff"));
	CHECK(list.declared == 0xffffffff && list.items.empty() && !list.clean);

	const std::vector<FileItem> items = listing();
	list = parseFileList(listPayload(0xffffffff, items));
	CHECK(list.declared == 0xffffffff && list.items.size() == 4 && !list.clean);
	list = parseFileList(listPayload(5, items));
	CHECK(list.declared == 5 && list.items.size() == 4 && !list.clean);
	list = parseFileList(listPayload(3, items));
	CHECK(list.items.size() == 4 && !list.clean);

	list = parseFileList(unhex("00000000"));
	CHECK(list.clean && list.declared == 0 && list.items.empty());
	list = parseFileList(Bytes());
	CHECK(list.clean && list.items.empty() && list.declared == 0);
	CHECK(!parseFileList(unhex("010203")).clean);

	Bytes payload(4 + 0x38 * 2, 0);
	storeBe32(payload.data(), 2);
	payload[4 + 0x38 + 0x35] = 200;
	list = parseFileList(payload);
	CHECK(list.items.size() == 1 && !list.clean);

	const Bytes whole = listPayload(4, items);
	for (std::size_t n = 1; n < whole.size(); n++) {
		list = parseFileList(View(whole.data(), n));
		CHECK(!list.clean && list.items.size() <= 4);
	}
	list = parseFileList(concat(whole, Bytes(3, 0)));
	CHECK(list.items.size() == 4 && !list.clean);
}

} // namespace

int main()
{
	pathVectors();
	createFolderVectors();
	renameVectors();
	moveVectors();
	uploadVectors();
	downloadRequest();
	downloadReplies();
	fileLists();
	fileInfoFromServers();
	fileListRefusals();
	return 0;
}
