#include "server/accounts.hpp"
#include "server/accounts_wire.hpp"
#include "server/handlers.hpp"

#include <algorithm>

namespace kdx {
namespace srv {
namespace {

ErrorCode codeFor(Accounts::Refusal refusal)
{
	switch (refusal) {
	case Accounts::Refusal::Invalid: return err::kInvalid;
	case Accounts::Refusal::NoSuch: return err::kNoSuch;
	case Accounts::Refusal::Taken: return err::kTaken;
	default: return err::kDenied;
	}
}

void refuse(Session &session, const Request &request, Accounts::Refusal refusal,
            const std::string &error)
{
	if (refusal == Accounts::Refusal::Unwritten || refusal == Accounts::Refusal::Full)
		session.hub().log(logSafe(session.login()) + ": " + logSafe(error, 200));
	session.refuse(request, codeFor(refusal));
}

std::uint64_t kdxTime(const Hub &hub)
{
	return unixSecondsToKdx(hub.now());
}

// The raw login 508 and 509 carry; empty when it cannot name an account.
std::string loginIn(View payload)
{
	if (payload.size() > acct::kLoginMax)
		return std::string();
	return wireText(payload);
}

Account accountOf(const acct::Record &record)
{
	Account a;
	a.login = record.login;
	a.realName = record.realName;
	a.key = record.key;
	a.classId = record.classId;
	a.values = record.values;
	a.mask = record.mask;
	return a;
}

void getAccountClass(Session &session, const Request &request)
{
	if (!session.may(priv::kViewAccounts))
		return session.refuse(request, err::kDenied);
	const std::optional<std::uint8_t> id = request.payload.u8(0);
	if (!id)
		return session.refuse(request, err::kInvalid);
	const std::vector<Accounts::Class> &classes = session.hub().accounts().classes();
	if (*id >= classes.size())
		return session.refuse(request, err::kNoSuch);
	session.reply(request, acct::kClassInfo, acct::buildClassInfo(classes[*id]));
}

void setAccountClass(Session &session, const Request &request)
{
	if (!session.may(priv::kModifyAccounts))
		return session.refuse(request, err::kDenied);
	const std::optional<acct::ClassChange> change = acct::parseSetClass(request.payload);
	if (!change)
		return session.refuse(request, err::kInvalid);
	Hub &hub = session.hub();
	std::string error;
	const Accounts::Refusal refusal = hub.accounts().setClass(
	    change->id, change->name, change->bits, session.login(), kdxTime(hub), error);
	if (refusal != Accounts::Refusal::None)
		return refuse(session, request, refusal, error);
	session.done(request);
	hub.log(logSafe(session.login()) + " changed the class " +
	        logSafe(hub.accounts().className(change->id)));
	hub.accountsChanged();
}

void getClassList(Session &session, const Request &request)
{
	if (!session.may(priv::kViewClassList))
		return session.refuse(request, err::kDenied);
	session.reply(request, acct::kClassList,
	              acct::buildClassList(session.hub().accounts().classes()));
}

void createAccount(Session &session, const Request &request)
{
	if (!session.may(priv::kCreateAccounts))
		return session.refuse(request, err::kDenied);
	const std::optional<acct::Record> record = acct::parseRecord(request.payload);
	if (!record)
		return session.refuse(request, err::kInvalid);
	Hub &hub = session.hub();
	std::string error;
	const Accounts::Refusal refusal = hub.accounts().create(
	    accountOf(*record), record->comments, session.login(), kdxTime(hub), error);
	if (refusal != Accounts::Refusal::None)
		return refuse(session, request, refusal, error);
	session.done(request);
	hub.log(logSafe(session.login()) + " created the account " + logSafe(record->login) +
	        " in the class " + logSafe(hub.accounts().className(record->classId)));
}

void deleteAccount(Session &session, const Request &request)
{
	if (!session.may(priv::kModifyAccounts))
		return session.refuse(request, err::kDenied);
	const std::string login = loginIn(request.payload);
	if (login.empty())
		return session.refuse(request, err::kNoSuch);
	Hub &hub = session.hub();
	std::string error;
	const Accounts::Refusal refusal = hub.accounts().erase(login, error);
	if (refusal != Accounts::Refusal::None)
		return refuse(session, request, refusal, error);
	session.push(acct::kDeleted, Bytes(login.begin(), login.end()));
	session.unanswered(request);
	hub.log(logSafe(session.login()) + " deleted the account " + logSafe(login));
	hub.accountsChanged();
}

void getAccount(Session &session, const Request &request)
{
	if (!session.may(priv::kViewAccounts))
		return session.refuse(request, err::kDenied);
	const std::string login = loginIn(request.payload);
	const Accounts::Entry *entry = login.empty() ? nullptr : session.hub().accounts().exact(login);
	if (!entry)
		return session.refuse(request, err::kNoSuch);
	session.reply(request, acct::kInfo, acct::buildAccountInfo(*entry));
}

void setAccount(Session &session, const Request &request)
{
	if (!session.may(priv::kModifyAccounts))
		return session.refuse(request, err::kDenied);
	const std::optional<acct::Record> record = acct::parseRecord(request.payload);
	if (!record)
		return session.refuse(request, err::kInvalid);
	Hub &hub = session.hub();
	Accounts &accounts = hub.accounts();
	const Accounts::Entry *target = record->fourth.empty() ? nullptr : accounts.exact(record->fourth);
	if (!target)
		return session.refuse(request, err::kNoSuch);
	const std::string old = target->account.login;
	const std::uint8_t oldClass = target->account.classId;

	Accounts::Change change;
	change.account = accountOf(*record);
	change.comments = record->comments;
	change.keepKey = acct::isPlaceholderKey(record->key);
	std::string error;
	const Accounts::Refusal refusal =
	    accounts.modify(old, change, session.login(), kdxTime(hub), error);
	if (refusal != Accounts::Refusal::None)
		return refuse(session, request, refusal, error);
	session.done(request);
	hub.log(logSafe(session.login()) + " changed the account " + logSafe(old) +
	        (old == record->login ? std::string() : " to " + logSafe(record->login)));
	hub.accountsChanged();
	if (record->classId == oldClass)
		return;
	for (Session *s : hub.sessions())
		if (acct::sameLogin(s->login(), old) || acct::sameLogin(s->login(), record->login))
			hub.announceUser(*s);
}

void getAccountList(Session &session, const Request &request)
{
	if (!session.may(priv::kViewAccounts))
		return session.refuse(request, err::kDenied);
	session.reply(request, acct::kList,
	              acct::buildAccountList(session.hub().accounts().entries()));
}

void changeOwnPassword(Session &session, const Request &request)
{
	if (!session.may(priv::kChangeOwnPassword))
		return session.refuse(request, err::kDenied);
	MasterKey key{};
	if (request.payload.size() != key.size())
		return session.refuse(request, err::kInvalid);
	std::copy(request.payload.data(), request.payload.data() + key.size(), key.begin());
	Hub &hub = session.hub();
	std::string error;
	const Accounts::Refusal refusal =
	    hub.accounts().setKey(session.login(), key, kdxTime(hub), error);
	if (refusal != Accounts::Refusal::None)
		return refuse(session, request, refusal, error);
	session.reply(request, acct::kPasswordChanged, Bytes());
	hub.log(logSafe(session.login()) + " changed the password of the account");
}

} // namespace

bool handleAccounts(Session &session, const Request &request)
{
	switch (request.type) {
	case acct::kGetClass: getAccountClass(session, request); return true;
	case acct::kSetClass: setAccountClass(session, request); return true;
	case acct::kGetClassList: getClassList(session, request); return true;
	case acct::kCreate: createAccount(session, request); return true;
	case acct::kDelete: deleteAccount(session, request); return true;
	case acct::kGet: getAccount(session, request); return true;
	case acct::kSet: setAccount(session, request); return true;
	case acct::kGetList: getAccountList(session, request); return true;
	case acct::kChangePassword: changeOwnPassword(session, request); return true;
	default: return false;
	}
}

} // namespace srv
} // namespace kdx
