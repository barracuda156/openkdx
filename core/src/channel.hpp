#pragma once

#include "link.hpp"

#include <chrono>
#include <string>
#include <vector>

#include <sys/socket.h>

namespace kdx {

using Clock = std::chrono::steady_clock;

struct Address {
	sockaddr_storage addr{};
	socklen_t len = 0;
};

// The same host at another port.
Address withPort(Address address, std::uint16_t port);

// Looks a host up. It blocks, so it belongs on a thread of its own.
std::vector<Address> resolveHost(const std::string &host, std::uint16_t port, std::string &error);

// A pipe one thread writes to in order to wake another out of select().
class WakePipe {
public:
	WakePipe();
	~WakePipe();
	WakePipe(const WakePipe &) = delete;
	WakePipe &operator=(const WakePipe &) = delete;

	int readFd() const { return fds_[0]; }
	void signal();
	void drain();

private:
	int fds_[2] = {-1, -1};
};

// One connection to a server: a non-blocking socket and the Link that speaks
// through it. Nothing here blocks; the owner calls in when select() says so.
class Channel {
public:
	enum class Status { Connecting, Handshake, Open, Failed };

	Channel(std::vector<Address> addresses, const MasterKey &key, const hs::OpenerSpec &spec);
	~Channel();
	Channel(const Channel &) = delete;
	Channel &operator=(const Channel &) = delete;

	Status status() const { return status_; }
	// A sentence for the user, set when the status is Failed.
	const std::string &error() const { return error_; }
	Link::Failure linkFailure() const { return link_.failure(); }
	Link &link() { return link_; }
	// The address that answered, for further connections to the same server.
	const Address &peer() const { return addresses_[index_]; }

	int fd() const { return fd_; }
	bool wantsWrite() const
	{
		return status_ == Status::Connecting || link_.outputSize() != 0;
	}
	Clock::time_point lastActivity() const { return lastActivity_; }

	void onReadable(FrameSink &sink);
	void onWritable();
	// Gives up on an address that does not answer while there is another.
	void onTick(Clock::time_point now);
	void fail(std::string why);

private:
	void tryConnect();
	void finishConnect();
	void flush();

	std::vector<Address> addresses_;
	std::size_t index_ = 0;
	Link link_;
	int fd_ = -1;
	Status status_ = Status::Connecting;
	std::string error_;
	Clock::time_point lastActivity_ = Clock::now();
	Bytes buffer_;
};

} // namespace kdx
