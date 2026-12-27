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

void getFileList(Session &session, const Request &request)
{
	const std::optional<Names> path = files::parsePath(request.payload);
	if (!path) {
		session.refuse(request, files::kBadPath);
		return;
	}
	std::vector<proto::FileItem> items;
	const ErrorCode code = session.hub().share().list(*path, items);
	if (!code.ok()) {
		session.refuse(request, code);
		return;
	}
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
	const ErrorCode code = session.hub().share().info(*path, item);
	if (!code.ok()) {
		session.refuse(request, code);
		return;
	}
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
	answer(session, request, session.hub().share().createFolder(r->parent, r->name),
	       "created the folder " + shown(path));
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
	const ErrorCode code = alias ? share.createAliases(r->destination, r->parent, r->names)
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
	answer(session, request, session.hub().share().moveToTrash(r->parent, r->names),
	       "put " + counted(r->names, r->parent) + " in the trash");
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
	answer(session, request, session.hub().share().rename(r->path, r->newName),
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
