#pragma once

// Stand-ins for the server's session layer, for testing the code that
// answers requests without any network.

#include "server/session.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace kdxtest {

using kdx::Bytes;
using kdx::srv::ErrorCode;
using kdx::srv::Privilege;
using kdx::srv::Request;

struct Sent {
	enum Kind { Reply, Done, Refused, Unanswered, Push };
	Kind kind = Push;
	std::uint32_t ref = 0; // of the request; 0 for a push
	std::uint32_t type = 0;
	Bytes payload;
	ErrorCode code;
};

class FakeHub;

class FakeSession final : public kdx::srv::Session {
public:
	FakeSession(FakeHub &hub, std::uint32_t id, std::string login) : hub_(hub), login_(std::move(login))
	{
		record.id = id;
		record.name = login_;
	}

	// For the test to set up and to look at.
	kdx::proto::UserRecord record;
	kdx::srv::PrivBits bits{};
	kdx::srv::AccountInfo info{2, "Guest", ""};
	std::string addr = "127.0.0.1";
	std::uint16_t portNumber = 50000;
	std::int64_t connected = 1700000000;
	std::int64_t active = 1700000000;
	std::vector<Sent> sent; // in order
	bool closed = false;
	std::string closeReason;

	void allow(Privilege p) { kdx::srv::set(bits, p); }
	void forbid(Privilege p) { kdx::srv::set(bits, p, false); }
	void allowAll() { bits.fill(0xff); }
	// What was sent since the last call.
	std::vector<Sent> take()
	{
		std::vector<Sent> out;
		out.swap(sent);
		return out;
	}

	std::uint32_t id() const override { return record.id; }
	const std::string &login() const override { return login_; }
	const kdx::srv::AccountInfo &account() const override { return info; }
	const kdx::proto::UserRecord &user() const override { return record; }
	const std::string &address() const override { return addr; }
	std::uint16_t port() const override { return portNumber; }
	std::int64_t connectedAt() const override { return connected; }
	std::int64_t lastActive() const override { return active; }
	const kdx::srv::PrivBits &privileges() const override { return bits; }

	void reply(const Request &to, std::uint32_t type, const Bytes &payload) override
	{
		sent.push_back({Sent::Reply, to.ref, type, payload, {}});
	}
	void done(const Request &to) override { sent.push_back({Sent::Done, to.ref, 1, {}, {}}); }
	void refuse(const Request &to, ErrorCode code) override
	{
		sent.push_back({Sent::Refused, to.ref, 1, {}, code});
	}
	void unanswered(const Request &to) override
	{
		sent.push_back({Sent::Unanswered, to.ref, 0, {}, {}});
	}
	void push(std::uint32_t type, const Bytes &payload) override
	{
		sent.push_back({Sent::Push, 0, type, payload, {}});
	}
	void close(const std::string &why) override
	{
		closed = true;
		closeReason = why;
	}
	kdx::srv::Hub &hub() override;

private:
	FakeHub &hub_;
	std::string login_;
};

class FakeHub final : public kdx::srv::Hub {
public:
	// For the test to set up and to look at. A store the code under test
	// asks for must have been set.
	kdx::ServerConfig cfg;
	kdx::srv::Accounts *accountsStore = nullptr;
	kdx::srv::Share *shareStore = nullptr;
	kdx::srv::NewsStore *newsStore = nullptr;
	kdx::srv::Chats *chatsStore = nullptr;
	std::vector<std::unique_ptr<FakeSession>> all; // oldest login first
	std::vector<std::string> lines;
	std::int64_t clock = 1700000000;
	int accountsChangedCalls = 0;
	std::vector<std::uint32_t> announced;

	// A new session with the next id and every privilege clear.
	FakeSession &login(const std::string &login)
	{
		all.push_back(std::make_unique<FakeSession>(*this, nextId_++, login));
		return *all.back();
	}
	void logout(FakeSession &session)
	{
		all.erase(std::remove_if(all.begin(), all.end(),
		                         [&](const auto &s) { return s.get() == &session; }),
		          all.end());
	}

	const kdx::ServerConfig &config() const override { return cfg; }
	kdx::srv::Accounts &accounts() override { return *accountsStore; }
	kdx::srv::Share &share() override { return *shareStore; }
	kdx::srv::NewsStore &news() override { return *newsStore; }
	kdx::srv::Chats &chats() override { return *chatsStore; }

	kdx::srv::Session *session(std::uint32_t id) override
	{
		for (const auto &s : all)
			if (s->id() == id)
				return s.get();
		return nullptr;
	}
	std::vector<kdx::srv::Session *> sessions() override
	{
		std::vector<kdx::srv::Session *> out;
		for (const auto &s : all)
			out.push_back(s.get());
		return out;
	}
	void broadcast(std::uint32_t type, const Bytes &payload,
	               const kdx::srv::Session *except = nullptr) override
	{
		for (const auto &s : all)
			if (s.get() != except)
				s->push(type, payload);
	}
	void accountsChanged() override { accountsChangedCalls++; }
	std::vector<std::pair<std::string, std::uint32_t>> bans;
	bool ban(const std::string &address, std::uint32_t seconds) override
	{
		bans.emplace_back(address, seconds);
		return address != "127.0.0.1";
	}
	void announceUser(kdx::srv::Session &session) override { announced.push_back(session.id()); }
	void log(const std::string &line) override { lines.push_back(line); }
	std::int64_t now() const override { return clock; }

private:
	std::uint32_t nextId_ = 1;
};

inline kdx::srv::Hub &FakeSession::hub()
{
	return hub_;
}

// Puts one request through a handler the way the session layer does. A
// handler that takes the request and answers nothing gets a Done recorded.
// Returns what the handler returned.
template <class Handler>
bool request(Handler handler, FakeSession &session, std::uint32_t type, const Bytes &payload,
             std::uint32_t ref = 0x1000)
{
	Request r;
	r.ref = ref;
	r.type = type;
	r.payload = kdx::View(payload);
	const std::size_t before = session.sent.size();
	const bool taken = handler(session, r);
	if (!taken)
		return false;
	bool answered = false;
	for (std::size_t i = before; i < session.sent.size(); i++)
		if (session.sent[i].kind != Sent::Push && session.sent[i].ref == ref)
			answered = true;
	if (!answered)
		session.done(r);
	return true;
}

} // namespace kdxtest
