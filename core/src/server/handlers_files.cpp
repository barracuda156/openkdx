#include "server/files_wire.hpp"
#include "server/handlers.hpp"
#include "server/share.hpp"

namespace kdx {
namespace srv {
namespace {

using proto::Names;
namespace op = proto::op;

constexpr std::size_t kListPayloadMax = 1 << 20;
constexpr std::size_t kLoggedPathMax = 200;

std::string shown(const Names &path)
{
	std::string out;
	for (const std::string &name : path)
		out += "/" + name;
	return logSafe(out.empty() ? "/" : out, kLoggedPathMax);
}

void answer(Session &session, const Request &request, ErrorCode code, const std::string &done)
{
	if (!code.ok()) {
		session.refuse(request, code);
		return;
	}
	session.hub().log(logSafe(session.login(), 32) + " " + done);
	session.done(request);
}

std::string counted(const Names &names, const Names &folder)
{
	if (names.size() == 1) {
		Names path = folder;
		path.push_back(names.front());
		return shown(path);
	}
	return std::to_string(names.size()) + " items in " + shown(folder);
}

Names parentOf(const Names &path)
{
	return path.empty() ? path : Names(path.begin(), path.end() - 1);
}

ErrorCode allowed(Session &session, const Names &folder, Rights needed)
{
	Rights have = 0;
	const ErrorCode code =
	    session.hub().share().rightsIn(folder, session.account().classId, have);
	if (!code.ok())
		return code;
	return (have & needed) == needed ? err::kOk : err::kDenied;
}

// Whether the session may learn that there is something at path.
ErrorCode mayLearnOf(Session &session, const Names &path)
{
	if (path.empty())
		return err::kOk;
	return allowed(session, parentOf(path), right::kSeeFolder | right::kSeeContent);
}

// A drop box can be listed, and is always empty.
void getFileList(Session &session, const Request &request)
{
	const std::optional<Names> path = files::parsePath(request.payload);
	if (!path) {
		session.refuse(request, files::kBadPath);
		return;
	}
	std::vector<proto::FileItem> items;
	ErrorCode code = mayLearnOf(session, *path);
	if (code.ok())
		code = allowed(session, *path, right::kSeeFolder);
	if (code.ok())
		code = session.hub().share().list(*path, items);
	if (!code.ok()) {
		session.refuse(request, code);
		return;
	}
	if (!allowed(session, *path, right::kSeeContent).ok())
		items.clear();
	std::size_t total = 4, keep = 0;
	while (keep < items.size() && total + files::listedLength(items[keep]) <= kListPayloadMax)
		total += files::listedLength(items[keep++]);
	items.resize(keep);
	session.reply(request, op::kFileList, files::buildFileList(items));
}

void getFileInfo(Session &session, const Request &request)
{
	const std::optional<Names> path = files::parsePath(request.payload);
	if (!path) {
		session.refuse(request, files::kBadPath);
		return;
	}
	proto::FileItem item;
	ErrorCode code = mayLearnOf(session, *path);
	if (code.ok())
		code = session.hub().share().info(*path, item);
	if (!code.ok()) {
		session.refuse(request, code);
		return;
	}
	if (item.isFolder() && !allowed(session, *path, right::kSeeContent).ok())
		item.folderWord = 0;
	session.reply(request, op::kFileInfo, files::buildFileInfo(item));
}

void createFolder(Session &session, const Request &request)
{
	if (!session.may(priv::kUpload)) {
		session.refuse(request, err::kDenied);
		return;
	}
	const auto r = files::parseCreateFolder(request.payload);
	if (!r) {
		session.refuse(request, files::kBadPath);
		return;
	}
	Names path = r->parent;
	path.push_back(r->name);
	ErrorCode code = allowed(session, r->parent, right::kCreateFolders);
	if (code.ok())
		code = session.hub().share().createFolder(r->parent, r->name);
	answer(session, request, code, "created the folder " + shown(path));
}

void moveOrAlias(Session &session, const Request &request, bool alias)
{
	if (!session.may(alias ? priv::kCreateAliases : priv::kMove)) {
		session.refuse(request, err::kDenied);
		return;
	}
	const auto r = files::parseMove(request.payload);
	if (!r) {
		session.refuse(request, files::kBadPath);
		return;
	}
	Share &share = session.hub().share();
	ErrorCode code = allowed(session, r->parent, alias ? right::kAliasOut : right::kMoveOut);
	if (code.ok())
		code = allowed(session, r->destination, alias ? right::kAliasIn : right::kMoveIn);
	if (code.ok())
		code = alias ? share.createAliases(r->destination, r->parent, r->names)
		             : share.move(r->destination, r->parent, r->names);
	answer(session, request, code,
	       (alias ? "made aliases of " : "moved ") + counted(r->names, r->parent) + " to " +
	           shown(r->destination));
}

void moveToTrash(Session &session, const Request &request)
{
	if (!session.may(priv::kDelete)) {
		session.refuse(request, err::kDenied);
		return;
	}
	const auto r = files::parseItems(request.payload);
	if (!r) {
		session.refuse(request, files::kBadPath);
		return;
	}
	ErrorCode code = allowed(session, r->parent, right::kDeleteItems);
	if (code.ok())
		code = session.hub().share().moveToTrash(r->parent, r->names);
	answer(session, request, code, "put " + counted(r->names, r->parent) + " in the trash");
}

void rename(Session &session, const Request &request)
{
	if (!session.may(priv::kRename)) {
		session.refuse(request, err::kDenied);
		return;
	}
	const auto r = files::parseRename(request.payload);
	if (!r) {
		session.refuse(request, files::kBadPath);
		return;
	}
	ErrorCode code = allowed(session, parentOf(r->path), right::kRenameItems);
	if (code.ok())
		code = session.hub().share().rename(r->path, r->newName);
	answer(session, request, code,
	       "renamed " + shown(r->path) + " to " + logSafe(r->newName, kLoggedPathMax));
}

void emptyTrash(Session &session, const Request &request)
{
	if (!session.may(priv::kEmptyTrash)) {
		session.refuse(request, err::kDenied);
		return;
	}
	answer(session, request, session.hub().share().emptyTrash(), "emptied the trash");
}

} // namespace

bool handleFiles(Session &session, const Request &request)
{
	switch (request.type) {
	case op::kGetFileList:
		getFileList(session, request);
		return true;
	case op::kGetFileInfo:
		getFileInfo(session, request);
		return true;
	case op::kCreateFolder:
		createFolder(session, request);
		return true;
	case op::kCreateAlias:
		moveOrAlias(session, request, true);
		return true;
	case op::kMove:
		moveOrAlias(session, request, false);
		return true;
	case op::kMoveToTrash:
		moveToTrash(session, request);
		return true;
	case op::kSetFileInfo:
		rename(session, request);
		return true;
	case files::kEmptyTrash:
		emptyTrash(session, request);
		return true;
	default:
		return false;
	}
}

} // namespace srv
} // namespace kdx
