#include "check.hpp"
#include "fake_hub.hpp"
#include "files.hpp"
#include "server/files_wire.hpp"
#include "server/handlers.hpp"
#include "server/share.hpp"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace kdx;
using namespace kdx::proto;
namespace files = kdx::srv::files;
using kdx::srv::ErrorCode;
using kdx::srv::Share;
using kdxtest::FakeHub;
using kdxtest::FakeSession;
using kdxtest::Sent;

namespace err = kdx::srv::err;
namespace priv = kdx::srv::priv;

namespace {

std::string scratch;

int hexDigit(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	return -1;
}

Bytes unhex(const std::string &s)
{
	Bytes out;
	for (std::size_t i = 0; i + 1 < s.size(); i += 2)
		out.push_back(static_cast<std::uint8_t>(hexDigit(s[i]) << 4 | hexDigit(s[i + 1])));
	return out;
}

Bytes concat(Bytes a, const Bytes &b)
{
	a.insert(a.end(), b.begin(), b.end());
	return a;
}

bool same(ErrorCode a, ErrorCode b) { return a.major == b.major && a.minor == b.minor; }

std::string at(const std::string &rel) { return scratch + "/" + rel; }

void writeFile(const std::string &path, const std::string &body)
{
	const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
	CHECK(fd >= 0);
	CHECK(::write(fd, body.data(), body.size()) == static_cast<ssize_t>(body.size()));
	::close(fd);
}

std::string readAll(int fd)
{
	std::string out;
	char buf[256];
	for (;;) {
		const ssize_t n = ::read(fd, buf, sizeof buf);
		CHECK(n >= 0);
		if (n == 0)
			return out;
		out.append(buf, static_cast<std::size_t>(n));
	}
}

std::string readFile(const std::string &path)
{
	const int fd = ::open(path.c_str(), O_RDONLY);
	CHECK(fd >= 0);
	const std::string out = readAll(fd);
	::close(fd);
	return out;
}

bool exists(const std::string &path)
{
	struct stat st;
	return ::lstat(path.c_str(), &st) == 0;
}

bool isDir(const std::string &path)
{
	struct stat st;
	return ::lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string realOf(const std::string &path)
{
	char buf[PATH_MAX];
	CHECK(::realpath(path.c_str(), buf));
	return buf;
}

std::size_t entriesIn(const std::string &dir)
{
	DIR *d = ::opendir(dir.c_str());
	CHECK(d);
	std::size_t n = 0;
	while (const dirent *e = ::readdir(d))
		if (std::strcmp(e->d_name, ".") != 0 && std::strcmp(e->d_name, "..") != 0)
			n++;
	::closedir(d);
	return n;
}

void removeAll(const std::string &path)
{
	struct stat st;
	if (::lstat(path.c_str(), &st) != 0)
		return;
	if (S_ISDIR(st.st_mode)) {
		::chmod(path.c_str(), 0755);
		std::vector<std::string> names;
		if (DIR *d = ::opendir(path.c_str())) {
			while (const dirent *e = ::readdir(d))
				if (std::strcmp(e->d_name, ".") != 0 && std::strcmp(e->d_name, "..") != 0)
					names.push_back(e->d_name);
			::closedir(d);
		}
		for (const std::string &n : names)
			removeAll(path + "/" + n);
		::rmdir(path.c_str());
	} else {
		::unlink(path.c_str());
	}
}

const FileItem *named(const FileList &list, const std::string &name)
{
	for (const FileItem &i : list.items)
		if (i.name == name)
			return &i;
	return nullptr;
}

const FileItem *named(const std::vector<FileItem> &items, const std::string &name)
{
	for (const FileItem &i : items)
		if (i.name == name)
			return &i;
	return nullptr;
}

const char kHello[] = "HELLO KDX DOWNLOAD TEST 1234567890ABCDEF";

// The share every test below starts from:
//   hello.txt blob.bin README Docs/notes.md Empty/ .hidden .secret/inner.txt
//   in-link -> hello.txt, out-link -> ../outside/far.txt, out-dir -> ../outside,
//   dangling -> nowhere, hid-link -> .secret
void makeShare()
{
	removeAll(at("root"));
	removeAll(at("outside"));
	CHECK(::mkdir(at("root").c_str(), 0755) == 0);
	CHECK(::mkdir(at("outside").c_str(), 0755) == 0);
	writeFile(at("root/hello.txt"), kHello);
	writeFile(at("root/blob.bin"), "blob");
	writeFile(at("root/README"), "read me");
	CHECK(::mkdir(at("root/Docs").c_str(), 0755) == 0);
	writeFile(at("root/Docs/notes.md"), "# notes");
	CHECK(::mkdir(at("root/Empty").c_str(), 0755) == 0);
	writeFile(at("root/.hidden"), "hidden");
	CHECK(::mkdir(at("root/.secret").c_str(), 0755) == 0);
	writeFile(at("root/.secret/inner.txt"), "inner");
	writeFile(at("outside/far.txt"), "far away");
	CHECK(::symlink(at("root/hello.txt").c_str(), at("root/in-link").c_str()) == 0);
	CHECK(::symlink("../outside/far.txt", at("root/out-link").c_str()) == 0);
	CHECK(::symlink(at("outside").c_str(), at("root/out-dir").c_str()) == 0);
	CHECK(::symlink("nowhere", at("root/dangling").c_str()) == 0);
	CHECK(::symlink(".secret", at("root/hid-link").c_str()) == 0);
}

// --- the wire ---------------------------------------------------------------

void wireRoundTrips()
{
	const std::string cafe = "Caf\xc3\xa9";
	const std::string cjk = "\xe4\xbd\xa0\xe5\xa5\xbd.txt";

	auto path = files::parsePath(*buildGetFileList({}));
	CHECK(path && path->empty());
	path = files::parsePath(unhex("0000"));
	CHECK(path && path->empty());
	path = files::parsePath(*buildGetFileList({"Uploads [UL]", cafe, cjk}));
	CHECK(path && *path == Names({"Uploads [UL]", cafe, cjk}));
	path = files::parsePath(unhex("000100000365e974"));
	CHECK(path && *path == Names({"\x65\xc3\xa9\x74"}));

	const auto folder = files::parseCreateFolder(*buildCreateFolder({"a", cafe}, "new " + cjk));
	CHECK(folder && folder->parent == Names({"a", cafe}) && folder->name == "new " + cjk);
	const auto atRoot = files::parseCreateFolder(*buildCreateFolder({}, "x"));
	CHECK(atRoot && atRoot->parent.empty() && atRoot->name == "x");
	Bytes owned = *buildCreateFolder({"a"}, "x");
	owned[0x17] = 5;
	owned = concat(owned, Bytes{'a', 'd', 'm', 'i', 'n'});
	const auto withOwner = files::parseCreateFolder(owned);
	CHECK(withOwner && withOwner->parent == Names({"a"}) && withOwner->name == "x");
	// As the original client sent it while it uploaded a folder.
	const auto whole = files::parseCreateFolder(
	    unhex("0000000000000000000000000000000000000000001700000002"
	          "00000c55706c6f616473205b554c5d000003786b62"));
	CHECK(whole && whole->parent == Names({"Uploads [UL]"}) && whole->name == "xkb");

	const auto rename = files::parseRename(*buildRename({"a", "b"}, cafe));
	CHECK(rename && rename->path == Names({"a", "b"}) && rename->newName == cafe);

	const auto items = files::parseItems(*buildMoveToTrash({"a"}, {"x", "y", cjk}));
	CHECK(items && items->parent == Names({"a"}) && items->names == Names({"x", "y", cjk}));
	const auto rootItems = files::parseItems(*buildMoveToTrash({}, {"x"}));
	CHECK(rootItems && rootItems->parent.empty() && rootItems->names == Names({"x"}));

	const auto move = files::parseMove(*buildMove({"d", "e"}, {}, {"x"}));
	CHECK(move && move->destination == Names({"d", "e"}) && move->parent.empty() &&
	      move->names == Names({"x"}));

	auto down = files::parseDownloadRequest(*buildDownloadRequest({"a", "f.txt"}, false));
	CHECK(down && down->path == Names({"a", "f.txt"}) && !down->plainBody);
	down = files::parseDownloadRequest(*buildDownloadRequest({cjk}, true));
	CHECK(down && down->path == Names({cjk}) && down->plainBody);

	UploadRequest up;
	up.folder = {"Uploads [UL]", cafe};
	up.name = cjk;
	up.mime = "text/plain";
	up.macType = "TEXT";
	up.macCreator = "ttxt";
	up.size = 5ULL << 32 | 7;
	up.created = 0x000003a251fd7b80;
	up.modified = 0x000003a251fd7b81;
	auto parsedUp = files::parseUploadRequest(*buildUploadRequest(up));
	CHECK(parsedUp && parsedUp->folder == up.folder && parsedUp->name == up.name);
	CHECK(parsedUp->mime == up.mime && parsedUp->macType == up.macType &&
	      parsedUp->macCreator == up.macCreator);
	CHECK(parsedUp->size == up.size && parsedUp->created == up.created &&
	      parsedUp->modified == up.modified);
	up.folder.clear();
	up.mime.clear();
	parsedUp = files::parseUploadRequest(*buildUploadRequest(up));
	CHECK(parsedUp && parsedUp->folder.empty() && parsedUp->mime.empty());

	const Bytes ready = files::buildUploadReady(98304);
	CHECK(ready == unhex("0000000000018000ffffffffffffffff0000000000000000"));
	CHECK(parseUploadReady(ready) == std::uint64_t(98304));
	CHECK(parseUploadReady(files::buildUploadReady(5ULL << 32)) == (5ULL << 32));

	srv::DownloadFile df;
	df.size = 40;
	df.created = 1700000000;
	df.modified = 1700000001;
	df.name = "hello.txt";
	df.mime = "text/plain";
	const Bytes reply = files::buildDownloadReply(df);
	CHECK(reply.size() == 95 && loadBe32(reply.data() + 0x30) == 1);
	const auto dr = parseDownloadReply(reply);
	CHECK(dr && dr->size == 40 && dr->name == "hello.txt" && dr->mime == "text/plain");
	CHECK(dr->created == unixSecondsToKdx(1700000000) &&
	      dr->modified == unixSecondsToKdx(1700000001));
	df.size = 5ULL << 32;
	df.name = cjk;
	CHECK(parseDownloadReply(files::buildDownloadReply(df))->size == 5ULL << 32);
	CHECK(parseDownloadReply(files::buildDownloadReply(df))->name == cjk);

	FileItem folderItem;
	folderItem.size = files::kFolderSize;
	folderItem.kindWord = files::kKindFolder;
	folderItem.folderWord = files::kListFolderWord;
	folderItem.subtype = files::kFolderSubtype;
	folderItem.name = "Docs";
	FileItem fileItem;
	fileItem.size = 5ULL << 32 | 3;
	fileItem.created = 0x000003a50460b998;
	fileItem.modified = 0x000003a50460b999;
	fileItem.kindWord = files::kKindFile;
	fileItem.name = cjk;
	fileItem.typeTag = "exttype/md ";
	FileItem aliasItem = folderItem;
	aliasItem.kindWord = files::kKindFolderAlias;
	aliasItem.name = "a";
	const std::vector<FileItem> three = {folderItem, fileItem, aliasItem};
	const Bytes listBytes = files::buildFileList(three);
	std::size_t expected = 4;
	for (const FileItem &i : three)
		expected += files::listedLength(i);
	CHECK(listBytes.size() == expected);
	const FileList list = parseFileList(listBytes);
	CHECK(list.clean && list.items.size() == 3 && list.declared == 3);
	CHECK(list.items[0].name == "Docs" && list.items[0].isFolder() && list.items[0].subtype == 3);
	CHECK(list.items[0].folderWord == 0xffff && list.items[0].size == 4096);
	CHECK(list.items[1].size == fileItem.size && list.items[1].typeTag == "exttype/md ");
	CHECK(list.items[1].created == fileItem.created && list.items[1].modified == fileItem.modified);
	CHECK(!list.items[1].isFolder() && list.items[2].isFolder() && list.items[2].isAlias());
	CHECK(files::buildFileList({}).empty());
	const FileList none = parseFileList(files::buildFileList({}));
	CHECK(none.clean && none.items.empty());

	// Byte for byte what the original server 1.620 sent (core/tests/test_files.cpp).
	FileItem volume;
	volume.size = 4096;
	volume.created = volume.modified = 0x000003a50460b998;
	volume.kindWord = files::kKindFolder;
	volume.folderWord = 4;
	volume.name = "Default";
	volume.typeTag = "folder";
	CHECK(files::buildFileInfo(volume) ==
	      unhex("00000039000000bf0000000000001000000003a50460b998000003a50460b998"
	            "0000000000000000000000020000000000000000000000040000000000070600"
	            "44656661756c74666f6c646572"));
	FileItem hello;
	hello.size = 40;
	hello.created = hello.modified = 0x000003a50460b998;
	hello.kindWord = files::kKindFileAlias;
	hello.name = "hello.txt";
	hello.typeTag = "text/plain";
	CHECK(files::buildFileInfo(hello) ==
	      unhex("00000039000000bf0000000000000028000003a50460b998000003a50460b998"
	            "0000000000000000000000040000000000000000000000000000000000090a00"
	            "68656c6c6f2e747874746578742f706c61696e"));
	FileItem sub;
	sub.size = 4096;
	sub.created = sub.modified = 0x000003a50465ca78;
	sub.kindWord = files::kKindFolderAlias;
	sub.folderWord = 3;
	sub.name = "sub";
	sub.typeTag = "alias/folder";
	const Bytes subBytes = files::buildFileInfo(sub);
	CHECK(subBytes == unhex("00000039000000bf0000000000001000000003a50465ca78000003a50465ca78"
	                        "0000000000000000000000440000000000000000000000030000000000030c00"
	                        "737562616c6961732f666f6c646572"));
	const auto info = parseFileInfo(subBytes);
	CHECK(info && info->name == "sub" && info->typeTag == "alias/folder" && info->isFolder() &&
	      info->isAlias() && info->folderWord == 3);
	const auto fileInfo = parseFileInfo(files::buildFileInfo(fileItem));
	CHECK(fileInfo && fileInfo->name == cjk && fileInfo->size == fileItem.size);
}

void malformedPayloads()
{
	for (const char *hex : {"00", "0001", "000100", "0001000005616263", "00010000016162",
	                        "000100000161ff", "0002000001610000"})
		CHECK(!files::parsePath(unhex(hex)));
	Writer many;
	many.u16(4097);
	for (int i = 0; i < 4097; i++) {
		many.u16(0);
		many.u8(1);
		many.u8('a');
	}
	CHECK(!files::parsePath(many.bytes()));

	const Bytes path = *buildGetFileList({"a", "bc"});
	for (std::size_t n = 1; n < path.size(); n++)
		CHECK(!files::parsePath(View(path.data(), n)));

	const Bytes folder = *buildCreateFolder({"a", "bc"}, "new");
	for (std::size_t n = 0; n < folder.size(); n++)
		CHECK(!files::parseCreateFolder(View(folder.data(), n)));
	CHECK(!files::parseCreateFolder(concat(folder, Bytes{0})));
	Bytes badBlock = folder;
	badBlock[0x15]--;
	badBlock[0x17] = 1;
	CHECK(!files::parseCreateFolder(badBlock));

	const Bytes rename = *buildRename({"a", "b"}, "c");
	for (std::size_t n = 0; n < rename.size(); n++)
		CHECK(!files::parseRename(View(rename.data(), n)));
	CHECK(!files::parseRename(concat(rename, Bytes{0})));
	Bytes otherField = rename;
	otherField[0x2b] = 2;
	CHECK(!files::parseRename(otherField));

	const Bytes items = *buildMoveToTrash({"a"}, {"x", "y"});
	for (std::size_t n = 0; n < items.size(); n++)
		CHECK(!files::parseItems(View(items.data(), n)));
	CHECK(!files::parseItems(concat(items, Bytes{0})));
	CHECK(!files::parseItems(concat(items, unhex("0000"))));

	const Bytes move = *buildMove({"d"}, {"a"}, {"x"});
	for (std::size_t n = 0; n < move.size(); n++)
		CHECK(!files::parseMove(View(move.data(), n)));
	CHECK(!files::parseMove(concat(move, Bytes{0})));
	CHECK(!files::parseMove(items));

	const Bytes down = *buildDownloadRequest({"a", "b"}, false);
	for (std::size_t n = 0; n < down.size(); n++)
		CHECK(!files::parseDownloadRequest(View(down.data(), n)) == (n < 24 || n > 24));
	CHECK(files::parseDownloadRequest(View(down.data(), 24))->path.empty());
	CHECK(!files::parseDownloadRequest(concat(down, Bytes{0})));

	UploadRequest up;
	up.folder = {"a"};
	up.name = "f";
	up.size = 1;
	const Bytes upload = *buildUploadRequest(up);
	for (std::size_t n = 0; n < upload.size(); n++)
		CHECK(!files::parseUploadRequest(View(upload.data(), n)));
	CHECK(!files::parseUploadRequest(concat(upload, Bytes{0})));
	Bytes longPath = upload;
	longPath[0x47]++;
	CHECK(!files::parseUploadRequest(longPath));
	Bytes longName = upload;
	longName[0x48] = 0xff;
	CHECK(!files::parseUploadRequest(longName));
}

// --- names and types --------------------------------------------------------

void namesAndTypes()
{
	using files::NameKind;
	CHECK(files::judgeName("hello.txt") == NameKind::Good);
	CHECK(files::judgeName("Caf\xc3\xa9 \xe2\x98\x95") == NameKind::Good);
	CHECK(files::judgeName(std::string(255, 'n')) == NameKind::Good);
	CHECK(files::judgeName(std::string(256, 'n')) == NameKind::Bad);
	CHECK(files::judgeName("") == NameKind::Bad);
	CHECK(files::judgeName(".") == NameKind::Bad);
	CHECK(files::judgeName("..") == NameKind::Bad);
	CHECK(files::judgeName("a/b") == NameKind::Bad);
	CHECK(files::judgeName("/") == NameKind::Bad);
	CHECK(files::judgeName(std::string("a\0b", 3)) == NameKind::Bad);
	CHECK(files::judgeName(".Trash") == NameKind::Hidden);
	CHECK(files::judgeName("...") == NameKind::Hidden);
	CHECK(files::judgeName("a..b") == NameKind::Good);

	struct Case {
		const char *name;
		std::uint8_t code;
		const char *tag;
		const char *mime;
	};
	const Case cases[] = {
	    {"hello.txt", 0x10, "", "text/plain"},   {"LOUD.TXT", 0x10, "", "text/plain"},
	    {"prog.c", 0x11, "", "text/source"},     {"g.htm", 0x12, "", "text/html"},
	    {"c.jpg", 0x1f, "", "image/jpeg"},       {"doc.pdf", 0x4b, "", "app/pdf"},
	    {"data.zip", 0x3d, "", "archive/zip"},   {"song.mp3", 0x2c, "", "audio/mpeg"},
	    {"blob.bin", 0x00, "exttype/bin", "exttype/bin"},
	    {"a.abc", 0x00, "exttype/abc", "exttype/abc"},
	    {"notes.md", 0x00, "exttype/md ", "exttype/md "},
	    {"x.Q", 0x00, "exttype/q  ", "exttype/q  "},
	    {"README", 0x01, "", "data"},            {"b.abcd", 0x01, "", "data"},
	    {"d.jpeg", 0x01, "", "data"},            {"h.html", 0x01, "", "data"},
	    {"i.text", 0x01, "", "data"},            {"trailing.", 0x01, "", "data"},
	};
	for (const Case &c : cases) {
		const files::FileType t = files::typeOfName(c.name);
		CHECK(t.code == c.code && t.listingTag == c.tag && t.mime == c.mime);
	}

	CHECK(files::partialName("up.bin") == ".up.bin.kdxpart");
	const std::string longest(255 - 9, 'n');
	CHECK(files::partialName(longest) == "." + longest + ".kdxpart");
	const std::string hashed = files::partialName(longest + "n");
	CHECK(hashed.size() == 1 + 40 + 8 && hashed[0] == '.' &&
	      hashed.compare(41, 8, ".kdxpart") == 0);
	CHECK(hashed != files::partialName(longest + "m"));
}

// --- the share on disk ------------------------------------------------------

void openingTheShare()
{
	std::string error;
	Share missing(at("fresh"), false);
	CHECK(missing.open(error) && isDir(at("fresh")));
	CHECK(missing.root() == realOf(at("fresh")));

	CHECK(::symlink(at("fresh").c_str(), at("fresh-link").c_str()) == 0);
	Share linked(at("fresh-link"), false);
	CHECK(linked.open(error) && linked.root() == realOf(at("fresh")));

	writeFile(at("plain-file"), "x");
	Share notFolder(at("plain-file"), false);
	error.clear();
	CHECK(!notFolder.open(error) && !error.empty());
	Share deep(at("no/such/place"), false);
	error.clear();
	CHECK(!deep.open(error) && !error.empty());
	Share none("", false);
	CHECK(!none.open(error));

	Share unopened(at("fresh"), false);
	std::vector<FileItem> items;
	CHECK(same(unopened.list({}, items), err::kDenied));
	srv::DownloadFile df;
	CHECK(same(unopened.openDownload({"x"}, df), err::kDenied));
	removeAll(at("fresh"));
	removeAll(at("fresh-link"));
	removeAll(at("plain-file"));
}

void listingAndLinks()
{
	makeShare();
	std::string error;
	Share share(at("root"), false);
	CHECK(share.open(error));

	std::vector<FileItem> items;
	CHECK(share.list({}, items).ok());
	std::vector<std::string> names;
	for (const FileItem &i : items)
		names.push_back(i.name);
	CHECK(names == std::vector<std::string>({"Docs", "Empty", "blob.bin", "hello.txt", "in-link",
	                                         "README"}));

	const FileItem *hello = named(items, "hello.txt");
	CHECK(hello->kindWord == 1 && hello->size == 40 && hello->subtype == 0x10 &&
	      hello->typeTag.empty() && hello->folderWord == 0);
	CHECK(hello->modified != 0 && hello->created != 0);
	const FileItem *blob = named(items, "blob.bin");
	CHECK(blob->subtype == 0 && blob->typeTag == "exttype/bin" && blob->size == 4);
	CHECK(named(items, "README")->subtype == 1 && named(items, "README")->typeTag.empty());
	const FileItem *docs = named(items, "Docs");
	CHECK(docs->kindWord == 2 && docs->size == 4096 && docs->folderWord == 0xffff &&
	      docs->subtype == 3 && docs->id == 0);
	const FileItem *alias = named(items, "in-link");
	CHECK(alias->kindWord == 4 && alias->size == 40 && alias->subtype == 0x10);

	CHECK(share.list({"Docs"}, items).ok() && items.size() == 1);
	CHECK(items[0].name == "notes.md" && items[0].typeTag == "exttype/md ");
	CHECK(share.list({"Empty"}, items).ok() && items.empty());

	CHECK(same(share.list({"nowhere"}, items), err::kNoFolder));
	CHECK(same(share.list({"hello.txt"}, items), err::kNotFolder));
	CHECK(same(share.list({".secret"}, items), err::kNoFolder));
	CHECK(same(share.list({"hid-link"}, items), err::kNoFolder));
	CHECK(same(share.list({"out-dir"}, items), err::kNoFolder));
	CHECK(same(share.list({"dangling"}, items), err::kNoFolder));
	CHECK(same(share.list({".."}, items), files::kBadPath));
	CHECK(same(share.list({"Docs", "."}, items), files::kBadPath));
	CHECK(same(share.list({"a/b"}, items), files::kBadPath));
	CHECK(same(share.list({std::string(256, 'n')}, items), files::kBadPath));
	CHECK(same(share.list({std::string(255, 'n')}, items), err::kNoFolder));
	CHECK(same(share.list(Names(65, "Docs"), items), files::kBadPath));
	CHECK(same(share.list(Names(17, std::string(255, 'n')), items), files::kBadPath));
	CHECK(same(share.list(Names(16, std::string(255, 'n')), items), err::kNoFolder));

	FileItem item;
	CHECK(share.info({}, item).ok());
	CHECK(item.name == "Default" && item.typeTag == "folder" && item.kindWord == 2 &&
	      item.folderWord == 6 && item.size == 4096 && item.subtype == 0);
	CHECK(share.info({"Docs"}, item).ok() && item.folderWord == 1 && item.name == "Docs");
	CHECK(share.info({"hello.txt"}, item).ok());
	CHECK(item.typeTag == "text/plain" && item.kindWord == 1 && item.size == 40 &&
	      item.subtype == 0 && item.folderWord == 0);
	CHECK(share.info({"in-link"}, item).ok() && item.kindWord == 4 && item.name == "in-link" &&
	      item.typeTag == "text/plain");
	CHECK(share.info({"README"}, item).ok() && item.typeTag == "data");
	CHECK(same(share.info({"out-link"}, item), err::kNoItem));
	CHECK(same(share.info({"dangling"}, item), err::kNoItem));
	CHECK(same(share.info({".hidden"}, item), err::kNoItem));
	CHECK(same(share.info({".secret", "inner.txt"}, item), err::kNoItem));
	CHECK(same(share.info({"hid-link", "inner.txt"}, item), err::kNoItem));
	CHECK(same(share.info({"x/y"}, item), files::kBadPath));

	srv::DownloadFile df;
	CHECK(share.openDownload({"hello.txt"}, df).ok());
	CHECK(df.size == 40 && df.name == "hello.txt" && df.mime == "text/plain");
	CHECK(df.modified != 0 && readAll(df.fd) == kHello);
	CHECK((::fcntl(df.fd, F_GETFD) & FD_CLOEXEC) != 0);
	::close(df.fd);
	df = srv::DownloadFile();
	CHECK(share.openDownload({"in-link"}, df).ok());
	CHECK(df.name == "in-link" && df.mime == "text/plain" && readAll(df.fd) == kHello);
	::close(df.fd);
	CHECK(share.openDownload({"README"}, df).ok() && df.mime == "data");
	::close(df.fd);
	df = srv::DownloadFile();
	CHECK(same(share.openDownload({"Docs"}, df), err::kNotFile) && df.fd == -1);
	CHECK(same(share.openDownload({}, df), err::kNotFile));
	CHECK(same(share.openDownload({"nothing.txt"}, df), err::kNoFile));
	CHECK(same(share.openDownload({".hidden"}, df), err::kNoFile));
	CHECK(same(share.openDownload({"out-link"}, df), err::kNoFile));
	CHECK(same(share.openDownload({"dangling"}, df), err::kNoFile));
	CHECK(same(share.openDownload({"out-dir", "far.txt"}, df), err::kNoFile));
	CHECK(same(share.openDownload({"..", "outside", "far.txt"}, df), files::kBadPath));

	Share open(at("root"), true);
	CHECK(open.open(error));
	CHECK(open.list({}, items).ok());
	const FileItem *outLink = named(items, "out-link");
	const FileItem *outDir = named(items, "out-dir");
	CHECK(outLink && outLink->kindWord == 4 && outLink->size == 8);
	CHECK(outDir && outDir->kindWord == 0x44 && outDir->isFolder() && outDir->size == 4096);
	CHECK(!named(items, "dangling") && !named(items, "hid-link") && !named(items, ".hidden"));
	CHECK(open.list({"out-dir"}, items).ok() && items.size() == 1 && items[0].name == "far.txt");
	CHECK(open.info({"out-dir"}, item).ok() && item.typeTag == "alias/folder" &&
	      item.kindWord == 0x44 && item.folderWord == 1);
	CHECK(open.openDownload({"out-dir", "far.txt"}, df).ok() && readAll(df.fd) == "far away");
	::close(df.fd);
	CHECK(open.openDownload({"out-link"}, df).ok() && df.mime == "text/plain");
	::close(df.fd);
}

void writesOnDisk()
{
	makeShare();
	std::string error;
	Share share(at("root"), false);
	CHECK(share.open(error));

	const std::string cafe = "Caf\xc3\xa9 \xe2\x98\x95";
	CHECK(share.createFolder({}, cafe).ok() && isDir(at("root/" + cafe)));
	CHECK(share.createFolder({cafe}, std::string(255, 'n')).ok());
	CHECK(same(share.createFolder({}, std::string(256, 'n')), err::kBadName));
	CHECK(same(share.createFolder({}, cafe), err::kExists));
	CHECK(same(share.createFolder({}, ".x"), err::kBadName));
	CHECK(same(share.createFolder({}, "a/b"), err::kBadName));
	CHECK(same(share.createFolder({}, ".."), err::kBadName));
	CHECK(same(share.createFolder({"nowhere"}, "x"), err::kNoItem));
	CHECK(same(share.createFolder({".secret"}, "x"), err::kNoItem));
	CHECK(!exists(at("root/.secret/x")));
	std::vector<FileItem> items;
	CHECK(share.list({cafe}, items).ok() && items.size() == 1 &&
	      items[0].name == std::string(255, 'n'));

	CHECK(share.rename({"README"}, "Read Me").ok());
	CHECK(exists(at("root/Read Me")) && !exists(at("root/README")));
	CHECK(share.rename({"Read Me"}, "Read Me").ok());
	CHECK(share.rename({"Read Me"}, "read me").ok() && exists(at("root/read me")));
	CHECK(same(share.rename({"read me"}, "hello.txt"), err::kExists));
	CHECK(same(share.rename({"read me"}, ".dot"), err::kBadName));
	CHECK(same(share.rename({"read me"}, "a/b"), err::kBadName));
	CHECK(same(share.rename({"missing"}, "x"), err::kNoItem));
	CHECK(same(share.rename({".hidden"}, "visible"), err::kNoItem));
	CHECK(same(share.rename({}, "x"), err::kInvalid));
	CHECK(share.rename({"Docs", "notes.md"}, "notes.txt").ok() &&
	      exists(at("root/Docs/notes.txt")));
	CHECK(share.rename({"dangling"}, "broken").ok() && exists(at("root/broken")));

	CHECK(same(share.move({"Docs"}, {}, {"Docs"}), err::kInvalid));
	CHECK(share.createFolder({"Docs"}, "Inner").ok());
	CHECK(same(share.move({"Docs", "Inner"}, {}, {"Docs"}), err::kInvalid));
	CHECK(same(share.move({}, {}, {"hello.txt"}), err::kExists));
	CHECK(same(share.move({"Docs"}, {}, {"missing"}), err::kNoItem));
	CHECK(same(share.move({"nowhere"}, {}, {"hello.txt"}), err::kNoFolder));
	CHECK(same(share.move({"Docs"}, {}, {"hello.txt", ".hidden"}), err::kNoItem));
	CHECK(same(share.move({"Docs"}, {}, {}), files::kBadPath));
	CHECK(exists(at("root/hello.txt")));
	writeFile(at("root/Docs/blob.bin"), "other");
	CHECK(same(share.move({"Docs"}, {}, {"read me", "blob.bin"}), err::kExists));
	CHECK(exists(at("root/read me")) && readFile(at("root/blob.bin")) == "blob");
	CHECK(share.move({"Docs"}, {}, {"read me", "Empty"}).ok());
	CHECK(exists(at("root/Docs/read me")) && isDir(at("root/Docs/Empty")));
	CHECK(share.move({}, {"Docs"}, {"Empty"}).ok() && isDir(at("root/Empty")));

	CHECK(share.createAliases({"Docs"}, {}, {"hello.txt", "Empty"}).ok());
	char target[PATH_MAX];
	const ssize_t n = ::readlink(at("root/Docs/hello.txt").c_str(), target, sizeof target);
	CHECK(n > 0 && std::string(target, static_cast<std::size_t>(n)) ==
	                   realOf(at("root/hello.txt")));
	CHECK(share.list({"Docs"}, items).ok());
	CHECK(named(items, "hello.txt")->kindWord == 4 && named(items, "Empty")->kindWord == 0x44);
	CHECK(share.move({"Empty"}, {"Docs"}, {"hello.txt"}).ok());
	srv::DownloadFile df;
	CHECK(share.openDownload({"Empty", "hello.txt"}, df).ok() && readAll(df.fd) == kHello);
	::close(df.fd);
	CHECK(share.createAliases({"Docs"}, {}, {"Empty"}).ok()); // a second one gets another name
	CHECK(realOf(at("root/Docs/Empty alias")) == realOf(at("root/Empty")));
	CHECK(same(share.createAliases({"Docs"}, {}, {"Empty"}), err::kExists));
	CHECK(same(share.createAliases({"Docs"}, {}, {"broken"}), err::kNoItem));
	CHECK(same(share.createAliases({"Docs"}, {}, {"out-link"}), err::kNoItem));
	CHECK(share.createAliases({"Docs"}, {}, {"in-link"}).ok());
	CHECK(::readlink(at("root/Docs/in-link").c_str(), target, sizeof target) > 0);
	CHECK(realOf(at("root/Docs/in-link")) == realOf(at("root/hello.txt")));

	CHECK(share.moveToTrash({}, {"blob.bin"}).ok());
	CHECK(!exists(at("root/blob.bin")) && readFile(at("root/.Trash/blob.bin")) == "blob");
	CHECK(share.moveToTrash({"Docs"}, {"blob.bin"}).ok());
	CHECK(readFile(at("root/.Trash/blob.bin.2")) == "other");
	CHECK(share.list({}, items).ok() && !named(items, ".Trash") && !named(items, "blob.bin"));
	CHECK(same(share.list({".Trash"}, items), err::kNoFolder));
	CHECK(same(share.moveToTrash({}, {"missing"}), err::kNoItem));
	CHECK(same(share.moveToTrash({}, {".Trash"}), err::kNoItem));
	CHECK(same(share.moveToTrash({}, {".."}), files::kBadPath));
	CHECK(share.moveToTrash({}, {"Docs", "broken"}).ok());
	CHECK(isDir(at("root/.Trash/Docs")) && exists(at("root/.Trash/broken")));
	CHECK(::symlink(at("outside").c_str(), at("root/.Trash/Docs/escape").c_str()) == 0);
	const std::string longName(255, 'L');
	writeFile(at("root/" + longName), "1");
	CHECK(share.moveToTrash({}, {longName}).ok());
	writeFile(at("root/" + longName), "2");
	CHECK(share.moveToTrash({}, {longName}).ok());
	CHECK(readFile(at("root/.Trash/" + longName.substr(0, 253) + ".2")) == "2");

	CHECK(share.emptyTrash().ok());
	CHECK(isDir(at("root/.Trash")) && entriesIn(at("root/.Trash")) == 0);
	CHECK(readFile(at("outside/far.txt")) == "far away");
	CHECK(share.emptyTrash().ok());
	removeAll(at("root/.Trash"));
	CHECK(share.emptyTrash().ok());
}

void uploads()
{
	makeShare();
	std::string error;
	Share share(at("root"), false);
	CHECK(share.open(error));

	srv::UploadFile up;
	const std::string first(5000, 'a'), rest(904, 'b');
	CHECK(share.beginUpload({}, "up.bin", 5000, up).ok());
	CHECK(up.held == 0 && up.fd >= 0 && up.target == realOf(at("root")) + "/up.bin");
	CHECK(up.partial == realOf(at("root")) + "/.up.bin.kdxpart");
	CHECK((::fcntl(up.fd, F_GETFD) & FD_CLOEXEC) != 0);
	CHECK(::write(up.fd, first.data(), first.size()) == 5000);
	::close(up.fd);
	share.abandonUpload(up);
	std::vector<FileItem> items;
	CHECK(share.list({}, items).ok() && !named(items, ".up.bin.kdxpart") && !named(items, "up.bin"));
	srv::DownloadFile df;
	CHECK(same(share.openDownload({".up.bin.kdxpart"}, df), err::kNoFile));

	srv::UploadFile again;
	CHECK(share.beginUpload({}, "up.bin", 5000, again).ok() && again.held == 4096);
	srv::UploadFile second;
	CHECK(same(share.beginUpload({}, "up.bin", 5000, second), err::kExists));
	CHECK(::write(again.fd, rest.data(), rest.size()) == 904);
	::close(again.fd);
	CHECK(share.finishUpload(again, 1000000000).ok());
	CHECK(readFile(at("root/up.bin")) == first.substr(0, 4096) + rest);
	CHECK(!exists(at("root/.up.bin.kdxpart")));
	struct stat st;
	CHECK(::stat(at("root/up.bin").c_str(), &st) == 0 && st.st_mtime == 1000000000);
	CHECK(same(share.finishUpload(again, 0), err::kInvalid));

	CHECK(same(share.beginUpload({}, "up.bin", 3, second), err::kExists));

	srv::UploadFile refused;
	CHECK(same(share.beginUpload({}, "Docs", 3, refused), err::kExists));
	CHECK(same(share.beginUpload({}, "in-link", 3, refused), err::kExists));
	CHECK(same(share.beginUpload({}, "dangling", 3, refused), err::kExists));
	CHECK(same(share.beginUpload({"nowhere"}, "x", 3, refused), err::kNoItem));
	CHECK(same(share.beginUpload({".secret"}, "x", 3, refused), err::kNoItem));
	CHECK(same(share.beginUpload({}, ".x", 3, refused), err::kBadName));
	CHECK(same(share.beginUpload({}, "..", 3, refused), err::kBadName));
	CHECK(same(share.beginUpload({"up.bin"}, "x", 3, refused), err::kNotFolder));
	CHECK(refused.fd == -1);
	CHECK(share.beginUpload({}, "a/b", 0, refused).ok());
	::close(refused.fd);
	CHECK(share.finishUpload(refused, 0).ok() && exists(at("root/a-b")));

	writeFile(at("root/Docs/.big.bin.kdxpart"), std::string(20, 'x'));
	srv::UploadFile big;
	CHECK(share.beginUpload({"Docs"}, "big.bin", 5, big).ok() && big.held == 0);
	CHECK(::fstat(big.fd, &st) == 0 && st.st_size == 0);
	CHECK(::write(big.fd, "abc", 3) == 3);
	::close(big.fd);
	CHECK(same(share.move({}, {}, {"Docs"}), err::kExists));
	CHECK(same(share.move({"Empty"}, {}, {"Docs"}), err::kDenied));
	CHECK(same(share.moveToTrash({}, {"Docs"}), err::kDenied));
	CHECK(same(share.rename({"Docs"}, "Papers"), err::kDenied));
	CHECK(same(share.finishUpload(big, 0), err::kInvalid));
	CHECK(readFile(at("root/Docs/.big.bin.kdxpart")) == "abc" && !exists(at("root/Docs/big.bin")));
	CHECK(share.beginUpload({"Docs"}, "big.bin", 5, big).ok() && big.held == 0);
	CHECK(::write(big.fd, "abcde", 5) == 5);
	::close(big.fd);
	CHECK(share.finishUpload(big, 0).ok() && readFile(at("root/Docs/big.bin")) == "abcde");
	CHECK(share.move({"Empty"}, {}, {"Docs"}).ok());

	const std::string longName(250, 'n');
	srv::UploadFile lng;
	CHECK(share.beginUpload({}, longName, 1, lng).ok());
	CHECK(lng.partial == realOf(at("root")) + "/" + files::partialName(longName));
	CHECK(files::partialName(longName).size() == 49);
	CHECK(::write(lng.fd, "z", 1) == 1);
	::close(lng.fd);
	CHECK(share.finishUpload(lng, 0).ok() && readFile(at("root/" + longName)) == "z");

	srv::UploadFile empty;
	CHECK(share.beginUpload({}, "empty.txt", 0, empty).ok());
	::close(empty.fd);
	CHECK(share.finishUpload(empty, 0).ok() && readFile(at("root/empty.txt")).empty());

	srv::UploadFile racing;
	CHECK(share.beginUpload({}, "race.txt", 1, racing).ok());
	CHECK(::write(racing.fd, "r", 1) == 1);
	::close(racing.fd);
	writeFile(at("root/race.txt"), "first");
	CHECK(same(share.finishUpload(racing, 0), err::kExists));
	CHECK(readFile(at("root/race.txt")) == "first");
}

// --- the handlers -----------------------------------------------------------

Sent one(FakeSession &s, std::uint32_t type, const Bytes &payload)
{
	s.take();
	CHECK(kdxtest::request(srv::handleFiles, s, type, payload));
	std::vector<Sent> sent = s.take();
	CHECK(sent.size() == 1 && sent[0].ref == 0x1000);
	return sent[0];
}

bool refused(const Sent &x, ErrorCode code)
{
	return x.kind == Sent::Refused && same(x.code, code);
}

FileList listOf(FakeSession &s, const Names &folder)
{
	const Sent x = one(s, op::kGetFileList, *buildGetFileList(folder));
	CHECK(x.kind == Sent::Reply && x.type == op::kFileList);
	const FileList list = parseFileList(x.payload);
	CHECK(list.clean);
	return list;
}

void handlers()
{
	makeShare();
	std::string error;
	Share share(at("root"), false);
	CHECK(share.open(error));
	FakeHub hub;
	hub.shareStore = &share;
	FakeSession &guest = hub.login("guest");
	FakeSession &admin = hub.login("admin");
	admin.info.classId = 0;

	for (std::uint32_t type : {404u, 406u, 408u, 410u, 412u, 413u, 415u, 416u, 418u, 420u, 422u,
	                           423u, 399u, 424u})
		CHECK(!kdxtest::request(srv::handleFiles, admin, type, Bytes()));
	CHECK(admin.sent.empty());

	FileList list = listOf(guest, {});
	CHECK(list.items.size() == 6 && list.items[0].name == "Docs");
	CHECK(named(list, "in-link")->isAlias() && !named(list, "in-link")->isFolder());
	Sent x = one(guest, op::kGetFileList, *buildGetFileList({"Empty"}));
	CHECK(x.kind == Sent::Reply && x.payload.empty());
	CHECK(listOf(guest, {"Docs"}).items.size() == 1);
	CHECK(refused(one(guest, op::kGetFileList, *buildGetFileList({"nowhere"})), err::kNoFolder));
	CHECK(refused(one(guest, op::kGetFileList, *buildGetFileList({"hello.txt"})), err::kNotFolder));
	CHECK(refused(one(guest, op::kGetFileList, *buildGetFileList({".secret"})), err::kNoFolder));
	CHECK(refused(one(guest, op::kGetFileList, *buildGetFileList({".."})), files::kBadPath));
	CHECK(refused(one(guest, op::kGetFileList, *buildGetFileList({"a/b"})), files::kBadPath));
	CHECK(refused(one(guest, op::kGetFileList, unhex("0001")), files::kBadPath));

	x = one(guest, op::kGetFileInfo, Bytes());
	CHECK(x.kind == Sent::Reply && x.type == op::kFileInfo);
	CHECK(Bytes(x.payload.begin(), x.payload.begin() + 8) == unhex("00000039000000bf"));
	auto info = parseFileInfo(x.payload);
	CHECK(info && info->name == "Default" && info->typeTag == "folder" && info->folderWord == 6);
	x = one(guest, op::kGetFileInfo, *buildPath({"hello.txt"}));
	info = parseFileInfo(x.payload);
	CHECK(info && info->typeTag == "text/plain" && info->size == 40 && info->kindWord == 1);
	CHECK(refused(one(guest, op::kGetFileInfo, *buildPath({"missing"})), err::kNoItem));
	CHECK(refused(one(guest, op::kGetFileInfo, *buildPath({".hidden"})), err::kNoItem));
	CHECK(refused(one(guest, op::kGetFileInfo, unhex("000100")), files::kBadPath));

	const Bytes newFolder = *buildCreateFolder({}, "New");
	CHECK(refused(one(guest, op::kCreateFolder, newFolder), err::kDenied));
	CHECK(!exists(at("root/New")));
	admin.allow(priv::kUpload);
	CHECK(one(admin, op::kCreateFolder, newFolder).kind == Sent::Done);
	CHECK(isDir(at("root/New")) && !hub.lines.empty());
	CHECK(refused(one(admin, op::kCreateFolder, newFolder), err::kExists));
	CHECK(refused(one(admin, op::kCreateFolder, *buildCreateFolder({"no"}, "x")), err::kNoItem));
	CHECK(refused(one(admin, op::kCreateFolder, *buildCreateFolder({}, ".x")), err::kBadName));
	CHECK(refused(one(admin, op::kCreateFolder, Bytes(0x17, 0)), files::kBadPath));

	const Bytes alias = *buildMove({"New"}, {}, {"hello.txt", "Docs"});
	CHECK(refused(one(guest, op::kCreateAlias, alias), err::kDenied));
	admin.allow(priv::kCreateAliases);
	CHECK(one(admin, op::kCreateAlias, alias).kind == Sent::Done);
	list = listOf(admin, {"New"});
	CHECK(named(list, "hello.txt")->kindWord == 4 && named(list, "Docs")->kindWord == 0x44);
	x = one(admin, op::kGetFileInfo, *buildPath({"New", "Docs"}));
	info = parseFileInfo(x.payload);
	CHECK(info && info->typeTag == "alias/folder" && info->kindWord == 0x44);
	CHECK(one(admin, op::kCreateAlias, alias).kind == Sent::Done);
	CHECK(refused(one(admin, op::kCreateAlias, alias), err::kExists));
	CHECK(refused(one(admin, op::kCreateAlias, Bytes()), files::kBadPath));

	const Bytes moveIt = *buildMove({"Empty"}, {}, {"README"});
	CHECK(refused(one(guest, op::kMove, moveIt), err::kDenied));
	admin.allow(priv::kMove);
	CHECK(one(admin, op::kMove, moveIt).kind == Sent::Done && exists(at("root/Empty/README")));
	CHECK(refused(one(admin, op::kMove, moveIt), err::kNoItem));
	CHECK(refused(one(admin, op::kMove, *buildMove({"New", "Docs"}, {}, {"Docs"})),
	              err::kInvalid));
	CHECK(refused(one(admin, op::kMove, concat(moveIt, Bytes{0})), files::kBadPath));

	const Bytes renameIt = *buildRename({"Empty", "README"}, "Read Me");
	CHECK(refused(one(guest, op::kSetFileInfo, renameIt), err::kDenied));
	admin.allow(priv::kRename);
	CHECK(one(admin, op::kSetFileInfo, renameIt).kind == Sent::Done);
	CHECK(exists(at("root/Empty/Read Me")));
	CHECK(refused(one(admin, op::kSetFileInfo, *buildRename({"blob.bin"}, "hello.txt")),
	              err::kExists));
	CHECK(refused(one(admin, op::kSetFileInfo, *buildRename({"blob.bin"}, "..")),
	              err::kBadName));
	Bytes otherField = *buildRename({"blob.bin"}, "x");
	otherField[0x2b] = 3;
	CHECK(refused(one(admin, op::kSetFileInfo, otherField), files::kBadPath));

	const Bytes trashIt = *buildMoveToTrash({}, {"blob.bin"});
	CHECK(refused(one(guest, op::kMoveToTrash, trashIt), err::kDenied));
	admin.allow(priv::kDelete);
	CHECK(one(admin, op::kMoveToTrash, trashIt).kind == Sent::Done);
	CHECK(exists(at("root/.Trash/blob.bin")) && !exists(at("root/blob.bin")));
	CHECK(refused(one(admin, op::kMoveToTrash, trashIt), err::kNoItem));
	CHECK(refused(one(admin, op::kMoveToTrash, *buildMoveToTrash({}, {})), files::kBadPath));
	CHECK(refused(one(admin, op::kMoveToTrash, unhex("0000")), files::kBadPath));

	CHECK(refused(one(guest, files::kEmptyTrash, Bytes()), err::kDenied));
	CHECK(exists(at("root/.Trash/blob.bin")));
	admin.allow(priv::kEmptyTrash);
	CHECK(one(admin, files::kEmptyTrash, Bytes()).kind == Sent::Done);
	CHECK(entriesIn(at("root/.Trash")) == 0);

	FakeSession &lister = hub.login("lister");
	for (FakeSession *s : {&guest, &admin, &lister})
		for (const Sent &sent : s->sent)
			CHECK(sent.kind != Sent::Push);
	CHECK(guest.sent.empty() && lister.sent.empty());
}

// What the tags in folder names let a class do that is not the administrators'.
void folderRules()
{
	CHECK(!srv::ruleNamed("Docs") && !srv::ruleNamed("") && !srv::ruleNamed("[UL] x"));
	CHECK(!srv::ruleNamed("UL]") && !srv::ruleNamed("[XX]") && !srv::ruleNamed("[]"));
	CHECK(srv::ruleNamed("Up [UL]") == &srv::kUploadsRule);
	CHECK(srv::ruleNamed("Box [a] [db]") == &srv::kDropBoxRule);

	removeAll(at("rules"));
	const char *const folders[] = {"", "/Up [UL]", "/Up [UL]/deep", "/Box [DB]", "/Box [DB]/sub",
	                               "/Box [DB]/open [UL]", "/Docs"};
	for (const char *f : folders)
		CHECK(::mkdir((at("rules") + f).c_str(), 0755) == 0);
	writeFile(at("rules/plain.txt"), "plain");
	writeFile(at("rules/Up [UL]/old.txt"), "old");
	writeFile(at("rules/Box [DB]/secret.txt"), "secret");
	CHECK(::symlink("Box [DB]", at("rules/mailbox").c_str()) == 0);
	CHECK(::symlink("Box [DB]/secret.txt", at("rules/peek.txt").c_str()) == 0);

	std::string error;
	Share share(at("rules"), false);
	CHECK(share.open(error));
	FakeHub hub;
	hub.shareStore = &share;
	FakeSession &user = hub.login("user");
	FakeSession &admin = hub.login("admin");
	user.info.classId = 1;
	admin.info.classId = 0;
	user.allowAll();
	admin.allowAll();

	const auto may = [&](const Names &folder, srv::Rights right) {
		srv::Rights have = 0;
		CHECK(share.rightsIn(folder, 1, have).ok());
		return (have & right) != 0;
	};
	namespace right = srv::right;
	CHECK(may({}, right::kReadFiles) && !may({}, right::kCreateFiles));
	CHECK(may({"Docs"}, right::kAliasOut) && !may({"Docs"}, right::kAliasIn));
	CHECK(may({"Up [UL]", "deep"}, right::kCreateFiles));
	CHECK(!may({"Up [UL]", "deep"}, right::kDeleteItems));
	CHECK(!may({"Up [UL]"}, right::kModifyContents));
	CHECK(may({"Box [DB]"}, right::kCreateFiles) && !may({"Box [DB]"}, right::kReadFiles));
	CHECK(!may({"mailbox"}, right::kSeeContent) && !may({"mailbox", "sub"}, right::kSeeContent));
	CHECK(may({"Box [DB]", "open [UL]"}, right::kReadFiles));
	CHECK(!may({"Box [DB]", "none"}, right::kReadFiles) && may({"none"}, right::kReadFiles));
	srv::Rights have = 0;
	CHECK(share.rightsOver({"plain.txt"}, 1, have).ok() && (have & right::kReadFiles));
	CHECK(share.rightsOver({"peek.txt"}, 1, have).ok() && !(have & right::kReadFiles));
	CHECK(share.rightsOver({"mailbox", "secret.txt"}, 1, have).ok() && !(have & right::kReadFiles));
	CHECK(share.rightsOver({"peek.txt"}, 0, have).ok() && have == right::kAll);
	CHECK(same(share.rightsIn({".."}, 1, have), files::kBadPath) && have == 0);

	FileList list = listOf(user, {});
	CHECK(named(list, "Up [UL]")->subtype == 5 && named(list, "Up [UL]")->id == 0x2b);
	CHECK(named(list, "Box [DB]")->subtype == 4 && named(list, "Box [DB]")->id == 0x2c);
	CHECK(named(list, "Docs")->subtype == 3 && named(list, "Docs")->id == 0);

	// A drop box lists as empty, and what is in it cannot be told from what is not.
	for (const char *box : {"Box [DB]", "mailbox"}) {
		const Sent x = one(user, op::kGetFileList, *buildGetFileList({box}));
		CHECK(x.kind == Sent::Reply && x.payload.empty());
		for (const char *name : {"sub", "none", "secret.txt"}) {
			CHECK(refused(one(user, op::kGetFileList, *buildGetFileList({box, name})),
			              err::kDenied));
			CHECK(refused(one(user, op::kGetFileInfo, *buildPath({box, name})), err::kDenied));
		}
	}
	CHECK(listOf(admin, {"Box [DB]"}).items.size() == 3);
	Sent x = one(user, op::kGetFileInfo, *buildPath({"Box [DB]"}));
	CHECK(parseFileInfo(x.payload)->folderWord == 0);
	x = one(admin, op::kGetFileInfo, *buildPath({"Box [DB]"}));
	CHECK(parseFileInfo(x.payload)->folderWord == 3);

	CHECK(refused(one(user, op::kCreateFolder, *buildCreateFolder({}, "new")), err::kDenied));
	CHECK(refused(one(user, op::kCreateFolder, *buildCreateFolder({"Docs"}, "new")), err::kDenied));
	CHECK(one(user, op::kCreateFolder, *buildCreateFolder({"Up [UL]"}, "new")).kind == Sent::Done);
	CHECK(one(user, op::kCreateFolder, *buildCreateFolder({"Box [DB]"}, "new")).kind == Sent::Done);
	CHECK(refused(one(user, op::kCreateAlias, *buildMove({"Docs"}, {}, {"plain.txt"})),
	              err::kDenied));
	CHECK(refused(one(user, op::kCreateAlias, *buildMove({"Up [UL]"}, {"Box [DB]"}, {"secret.txt"})),
	              err::kDenied));
	CHECK(one(user, op::kCreateAlias, *buildMove({"Up [UL]"}, {}, {"plain.txt"})).kind == Sent::Done);
	CHECK(refused(one(user, op::kMove, *buildMove({"Up [UL]"}, {}, {"plain.txt"})), err::kDenied));
	CHECK(refused(one(user, op::kMove, *buildMove({"Docs"}, {"Up [UL]"}, {"old.txt"})), err::kDenied));
	CHECK(refused(one(user, op::kMoveToTrash, *buildMoveToTrash({"Up [UL]"}, {"old.txt"})),
	              err::kDenied));
	CHECK(refused(one(user, op::kSetFileInfo, *buildRename({"Box [DB]"}, "Box")), err::kDenied));
	CHECK(refused(one(user, op::kSetFileInfo, *buildRename({"Up [UL]", "old.txt"}, "x")),
	              err::kDenied));
	CHECK(one(admin, op::kMove, *buildMove({"Docs"}, {"Up [UL]"}, {"old.txt"})).kind == Sent::Done);
	CHECK(one(admin, op::kSetFileInfo, *buildRename({"Box [DB]"}, "Box")).kind == Sent::Done);
	CHECK(listOf(user, {"Box"}).items.size() == 4);
}

// HFS+ opens an item under names that differ in case or in characters it
// ignores. Elsewhere such names open nothing, and that is as good.
void spellings()
{
	removeAll(at("spelt"));
	for (const char *f : {"", "/.Trash", "/Box [DB]"})
		CHECK(::mkdir((at("spelt") + f).c_str(), 0755) == 0);
	writeFile(at("spelt/.Trash/gone.txt"), "gone");
	writeFile(at("spelt/.hidden"), "hidden");
	writeFile(at("spelt/Box [DB]/secret.txt"), "secret");
	const std::string ignored = "\xe2\x80\x8c"; // U+200C
	const std::string trash = ignored + ".Trash", box = "BOX [D" + ignored + "B]";
	const bool folds = exists(at("spelt/" + box));

	std::string error;
	Share share(at("spelt"), false);
	CHECK(share.open(error));
	FakeHub hub;
	hub.shareStore = &share;
	FakeSession &user = hub.login("user");
	user.allowAll();

	CHECK(refused(one(user, op::kGetFileList, *buildGetFileList({trash})), err::kNoFolder));
	CHECK(refused(one(user, op::kGetFileInfo, *buildPath({trash})), err::kNoItem));
	CHECK(refused(one(user, op::kGetFileInfo, *buildPath({ignored + ".hidden"})), err::kNoItem));
	srv::DownloadFile file;
	CHECK(!share.openDownload({ignored + ".hidden"}, file).ok());
	CHECK(!share.openDownload({trash, "gone.txt"}, file).ok());
	CHECK(!share.rename({ignored + ".hidden"}, "seen.txt").ok() && !exists(at("spelt/seen.txt")));

	srv::Rights have = 0;
	CHECK(share.rightsIn({box}, 1, have).ok());
	CHECK(((have & srv::right::kSeeContent) == 0) == folds);
	const Sent x = one(user, op::kGetFileList, *buildGetFileList({box}));
	CHECK(x.kind == Sent::Refused || x.payload.empty());

	srv::UploadFile first, second;
	CHECK(share.beginUpload({}, "Same.bin", 10, first).ok());
	const ErrorCode again = share.beginUpload({}, "sAME.bin", 10, second);
	CHECK(folds ? same(again, err::kExists) : again.ok());
	::close(first.fd);
	if (again.ok())
		::close(second.fd);
}

} // namespace

int main()
{
	const char *tmp = std::getenv("TMPDIR");
	std::string base = (tmp && *tmp ? std::string(tmp) : std::string("/tmp")) +
	                   "/kdx-srv-files-XXXXXX";
	std::vector<char> name(base.begin(), base.end());
	name.push_back('\0');
	CHECK(::mkdtemp(name.data()));
	scratch = name.data();

	wireRoundTrips();
	malformedPayloads();
	namesAndTypes();
	openingTheShare();
	listingAndLinks();
	writesOnDisk();
	uploads();
	handlers();
	folderRules();
	spellings();

	removeAll(scratch);
	CHECK(!exists(scratch));
	return 0;
}
