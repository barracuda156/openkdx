#include "server/handlers.hpp"
#include "server/news_store.hpp"
#include "server/news_wire.hpp"

#include <algorithm>
#include <cctype>

namespace kdx {
namespace srv {
namespace {

using Group = NewsStore::Group;

std::string who(const Session &session)
{
	return logSafe(session.user().name, 32);
}

void failed(Session &session, const Request &request, ErrorCode code, const std::string &error)
{
	if (!error.empty())
		session.hub().log("news: " + error);
	session.refuse(request, code);
}

bool inMask(std::uint32_t mask, std::uint8_t accountClass)
{
	return accountClass < 32 && (mask >> (31 - accountClass) & 1) != 0;
}

bool mayRead(const NewsStore &store, const Session &session, const Group &g)
{
	const std::optional<std::uint8_t> c = store.classOf(session);
	return !c || *c == NewsStore::kAdminClass || inMask(g.readMask, *c);
}

bool mayPost(const NewsStore &store, const Session &session, const Group &g)
{
	const std::optional<std::uint8_t> c = store.classOf(session);
	return !c || *c == NewsStore::kAdminClass || inMask(g.postMask, *c);
}

bool sameLogin(const std::string &a, const std::string &b)
{
	return a.size() == b.size() &&
	       std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
		       return std::tolower(static_cast<unsigned char>(x)) ==
		              std::tolower(static_cast<unsigned char>(y));
	       });
}

bool isGuest(const NewsStore &store, const Session &session)
{
	const std::optional<std::uint8_t> c = store.classOf(session);
	return session.login().empty() || sameLogin(session.login(), "guest") ||
	       (c && *c == NewsStore::kGuestClass);
}

// The poster always, and whoever else may read the group.
void tell(Session &session, const Group &g, std::uint32_t type, const Bytes &payload)
{
	const NewsStore &store = session.hub().news();
	bool reached = false;
	for (Session *s : session.hub().sessions()) {
		if (s == &session)
			reached = true;
		else if (!mayRead(store, *s, g))
			continue;
		s->push(type, payload);
	}
	if (!reached)
		session.push(type, payload);
}

std::uint32_t count32(const Group &g)
{
	return static_cast<std::uint32_t>(g.messages.size());
}

void createGroup(Session &session, const Request &request)
{
	if (!session.may(priv::kCreateModifyNewsgroups)) {
		session.refuse(request, err::kDenied);
		return;
	}
	const std::optional<news::GroupInfo> info = news::parseGroupInfo(request.payload);
	if (!info) {
		session.refuse(request, err::kInvalid);
		return;
	}
	std::uint32_t id = 0;
	std::string error;
	const ErrorCode code = session.hub().news().createGroup(*info, id, error);
	if (!code.ok()) {
		failed(session, request, code, error);
		return;
	}
	session.hub().log(who(session) + " created newsgroup " + std::to_string(id) + " (" +
	                  logSafe(info->name, 40) + ")");
	session.done(request);
}

void deleteGroup(Session &session, const Request &request)
{
	if (!session.may(priv::kCreateModifyNewsgroups)) {
		session.refuse(request, err::kDenied);
		return;
	}
	const std::optional<std::uint32_t> id = news::parseGroupId(request.payload);
	if (!id) {
		session.refuse(request, err::kInvalid);
		return;
	}
	std::string error;
	const ErrorCode code = session.hub().news().deleteGroup(*id, error);
	if (!code.ok()) {
		failed(session, request, code, error);
		return;
	}
	session.hub().log(who(session) + " deleted newsgroup " + std::to_string(*id));
	session.done(request);
}

void getGroup(Session &session, const Request &request)
{
	if (!session.may(priv::kViewNews)) {
		session.refuse(request, err::kDenied);
		return;
	}
	const std::optional<std::uint32_t> id = news::parseGroupId(request.payload);
	if (!id) {
		session.refuse(request, err::kInvalid);
		return;
	}
	const NewsStore &store = session.hub().news();
	const Group *g = store.group(*id);
	if (!g) {
		session.refuse(request, err::kNoSuch);
		return;
	}
	if (!mayRead(store, session, *g)) {
		session.refuse(request, err::kDenied);
		return;
	}
	news::GroupInfo info;
	info.id = g->id;
	info.newest = g->newest;
	info.readMask = g->readMask;
	info.postMask = g->postMask;
	info.extra = g->extra;
	info.count = static_cast<std::uint16_t>(std::min<std::size_t>(g->messages.size(), 0xffff));
	info.archiveKb = g->archiveKb;
	info.name = g->name;
	info.description = g->description;
	session.reply(request, news::op::kNewsgroupInfo, news::buildGroupInfo(info));
}

void setGroup(Session &session, const Request &request)
{
	if (!session.may(priv::kCreateModifyNewsgroups)) {
		session.refuse(request, err::kDenied);
		return;
	}
	const std::optional<news::GroupInfo> info = news::parseGroupInfo(request.payload);
	if (!info) {
		session.refuse(request, err::kInvalid);
		return;
	}
	std::string error;
	const ErrorCode code = session.hub().news().setGroup(*info, error);
	if (!code.ok()) {
		failed(session, request, code, error);
		return;
	}
	session.hub().log(who(session) + " changed newsgroup " + std::to_string(info->id) + " (" +
	                  logSafe(info->name, 40) + ")");
	session.done(request);
}

void getGroupList(Session &session, const Request &request)
{
	if (!session.may(priv::kViewNews)) {
		session.refuse(request, err::kDenied);
		return;
	}
	std::vector<proto::Newsgroup> list;
	for (const Group &g : session.hub().news().groups()) {
		proto::Newsgroup entry;
		entry.id = g.id;
		entry.timestamp = g.newest;
		entry.messages =
		    static_cast<std::uint16_t>(std::min<std::size_t>(g.messages.size(), 0xffff));
		entry.name = g.name;
		entry.description = g.description;
		list.push_back(std::move(entry));
	}
	session.reply(request, proto::op::kNewsgroupList, news::buildGroupList(list));
}

void getMessages(Session &session, const Request &request)
{
	if (!session.may(priv::kViewNews)) {
		session.refuse(request, err::kDenied);
		return;
	}
	const std::optional<std::uint32_t> id = news::parseGroupId(request.payload);
	if (!id) {
		session.refuse(request, err::kInvalid);
		return;
	}
	const NewsStore &store = session.hub().news();
	const Group *g = store.group(*id);
	if (!g) {
		session.refuse(request, err::kNoSuch);
		return;
	}
	if (!mayRead(store, session, *g)) {
		session.reply(request, proto::op::kNewsMessages,
		              news::buildMessages(g->id, {}, news::kHiddenMessagesWord));
		return;
	}
	session.reply(request, proto::op::kNewsMessages, news::buildMessages(g->id, g->messages));
}

void getMessage(Session &session, const Request &request)
{
	if (!session.may(priv::kViewNews)) {
		session.refuse(request, err::kDenied);
		return;
	}
	const std::optional<news::MessageRef> ref = news::parseMessageRef(request.payload);
	if (!ref) {
		session.refuse(request, err::kInvalid);
		return;
	}
	const NewsStore &store = session.hub().news();
	const Group *g = store.group(ref->group);
	if (!g) {
		session.refuse(request, err::kNoSuch);
		return;
	}
	if (!mayRead(store, session, *g)) {
		session.refuse(request, err::kDenied);
		return;
	}
	const proto::NewsMessage *m = store.message(ref->group, ref->message);
	if (!m) {
		session.refuse(request, err::kNoSuch);
		return;
	}
	session.reply(request, proto::op::kNewsMessage, news::buildMessage(g->id, *m));
}

void postMessage(Session &session, const Request &request)
{
	if (!session.may(priv::kPostNews)) {
		session.refuse(request, err::kDenied);
		return;
	}
	const std::optional<news::Post> post = news::parsePost(request.payload);
	if (!post || post->titleBytes > proto::kNewsTitleMax ||
	    post->bodyBytes > proto::kNewsBodyMax) {
		session.refuse(request, err::kInvalid);
		return;
	}
	NewsStore &store = session.hub().news();
	const Group *g = store.group(post->group);
	if (!g) {
		session.refuse(request, err::kNoSuch);
		return;
	}
	if (!mayPost(store, session, *g)) {
		session.refuse(request, err::kDenied);
		return;
	}
	proto::NewsMessage m;
	m.timestamp = unixSecondsToKdx(session.hub().now());
	m.from = session.user().name;
	m.login = session.login();
	m.title = post->title;
	m.body = post->body;
	std::string error;
	const ErrorCode code = store.post(post->group, m, error);
	if (!code.ok()) {
		failed(session, request, code, error);
		return;
	}
	g = store.group(post->group);
	tell(session, *g, proto::op::kNewsMessagePosted, news::buildNotice(g->id, m.id, count32(*g)));
	session.unanswered(request);
	session.hub().log(who(session) + " posted \"" + logSafe(m.title, 40) + "\" to newsgroup " +
	                  std::to_string(g->id) + " as message " + std::to_string(m.id));
}

void deleteMessage(Session &session, const Request &request)
{
	const std::optional<news::MessageRef> ref = news::parseMessageRef(request.payload);
	if (!ref) {
		session.refuse(request, err::kInvalid);
		return;
	}
	NewsStore &store = session.hub().news();
	const bool deleter = session.may(priv::kDeleteNews);
	const Group *g = store.group(ref->group);
	if (!deleter) {
		const bool ownLatest = g && !g->messages.empty() &&
		                       g->messages.back().id == ref->message &&
		                       sameLogin(g->messages.back().login, session.login());
		if (!ownLatest || isGuest(store, session)) {
			session.refuse(request, err::kDenied);
			return;
		}
	}
	std::string error;
	const ErrorCode code = store.deleteMessage(ref->group, ref->message, error);
	if (!code.ok()) {
		failed(session, request, code, error);
		return;
	}
	g = store.group(ref->group);
	tell(session, *g, proto::op::kNewsMessageDeleted,
	     news::buildNotice(g->id, ref->message, count32(*g)));
	session.unanswered(request);
	session.hub().log(who(session) + " deleted message " + std::to_string(ref->message) +
	                  " from newsgroup " + std::to_string(g->id) +
	                  (deleter ? "" : " (their own latest)"));
}

} // namespace

bool handleNews(Session &session, const Request &request)
{
	switch (request.type) {
	case news::op::kCreateNewsgroup:
		createGroup(session, request);
		return true;
	case news::op::kDeleteNewsgroup:
		deleteGroup(session, request);
		return true;
	case news::op::kGetNewsgroup:
		getGroup(session, request);
		return true;
	case news::op::kSetNewsgroup:
		setGroup(session, request);
		return true;
	case proto::op::kGetNewsgroupList:
		getGroupList(session, request);
		return true;
	case proto::op::kGetNewsMessages:
		getMessages(session, request);
		return true;
	case proto::op::kGetNewsMessage:
		getMessage(session, request);
		return true;
	case proto::op::kPostNewsMessage:
		postMessage(session, request);
		return true;
	case proto::op::kDeleteNewsMessage:
		deleteMessage(session, request);
		return true;
	default:
		return false;
	}
}

} // namespace srv
} // namespace kdx
