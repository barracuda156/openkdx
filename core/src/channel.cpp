#include "channel.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <unistd.h>

namespace kdx {
namespace {

constexpr std::size_t kReadChunk = 64 * 1024;
constexpr auto kAddressTimeout = std::chrono::seconds(8);

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

void setNonBlocking(int fd)
{
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	fcntl(fd, F_SETFD, FD_CLOEXEC);
}

} // namespace

Address withPort(Address address, std::uint16_t port)
{
	if (address.addr.ss_family == AF_INET6)
		reinterpret_cast<sockaddr_in6 &>(address.addr).sin6_port = htons(port);
	else
		reinterpret_cast<sockaddr_in &>(address.addr).sin_port = htons(port);
	return address;
}

std::vector<Address> resolveHost(const std::string &host, std::uint16_t port, std::string &error)
{
	addrinfo hints{};
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	addrinfo *list = nullptr;
	const std::string service = std::to_string(port);
	const int rc = getaddrinfo(host.c_str(), service.c_str(), &hints, &list);
	std::vector<Address> out;
	if (rc != 0) {
		error = gai_strerror(rc);
		return out;
	}
	for (const addrinfo *ai = list; ai; ai = ai->ai_next) {
		if (ai->ai_addrlen > sizeof(sockaddr_storage))
			continue;
		Address a;
		std::memcpy(&a.addr, ai->ai_addr, ai->ai_addrlen);
		a.len = static_cast<socklen_t>(ai->ai_addrlen);
		out.push_back(a);
	}
	freeaddrinfo(list);
	if (out.empty())
		error = "the name has no address";
	return out;
}

WakePipe::WakePipe()
{
	if (pipe(fds_) == 0) {
		setNonBlocking(fds_[0]);
		setNonBlocking(fds_[1]);
	}
}

WakePipe::~WakePipe()
{
	close(fds_[0]);
	close(fds_[1]);
}

void WakePipe::signal()
{
	const char byte = 1;
	// A full pipe already means "wake up".
	while (write(fds_[1], &byte, 1) == -1 && errno == EINTR)
		;
}

void WakePipe::drain()
{
	char sink[64];
	for (;;) {
		const ssize_t n = read(fds_[0], sink, sizeof sink);
		if (n > 0)
			continue;
		if (n == -1 && errno == EINTR)
			continue;
		break;
	}
}

Channel::Channel(std::vector<Address> addresses, const MasterKey &key, const hs::OpenerSpec &spec)
    : addresses_(std::move(addresses)), link_(key, spec)
{
	if (link_.state() == Link::State::Failed) {
		fail(link_.error());
		return;
	}
	if (addresses_.empty()) {
		fail("no address to connect to");
		return;
	}
	tryConnect();
}

Channel::~Channel()
{
	if (fd_ != -1)
		close(fd_);
}

void Channel::fail(std::string why)
{
	if (status_ == Status::Failed)
		return;
	status_ = Status::Failed;
	error_ = std::move(why);
	if (fd_ != -1) {
		close(fd_);
		fd_ = -1;
	}
}

// Starts on addresses_[index_] and moves on to the next one while they fail.
void Channel::tryConnect()
{
	int err = 0;
	for (; index_ < addresses_.size(); index_++) {
		const Address &a = addresses_[index_];
		fd_ = socket(a.addr.ss_family, SOCK_STREAM, 0);
		if (fd_ == -1) {
			err = errno;
			continue;
		}
		if (fd_ >= FD_SETSIZE) {
			err = EMFILE;
			close(fd_);
			fd_ = -1;
			continue;
		}
		setNonBlocking(fd_);
		int on = 1;
#ifdef SO_NOSIGPIPE
		setsockopt(fd_, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
		setsockopt(fd_, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
		setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);

		int rc;
		do
			rc = connect(fd_, reinterpret_cast<const sockaddr *>(&a.addr), a.len);
		while (rc == -1 && errno == EINTR);
		if (rc == 0) {
			status_ = Status::Handshake;
			lastActivity_ = Clock::now();
			flush();
			return;
		}
		if (errno == EINPROGRESS) {
			status_ = Status::Connecting;
			lastActivity_ = Clock::now();
			return;
		}
		err = errno;
		close(fd_);
		fd_ = -1;
	}
	index_ = addresses_.size() - 1;
	fail(std::string("cannot connect: ") + std::strerror(err));
}

void Channel::flush()
{
	while (status_ != Status::Failed && link_.outputSize() != 0) {
		const ssize_t n = send(fd_, link_.output(), link_.outputSize(), kSendFlags);
		if (n > 0) {
			link_.consumeOutput(static_cast<std::size_t>(n));
			lastActivity_ = Clock::now();
			continue;
		}
		if (n == -1 && errno == EINTR)
			continue;
		if (n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK))
			return;
		fail(std::string("the connection broke: ") + std::strerror(errno));
	}
}

// The socket became ready while its connect was pending: it is connected, or
// the attempt failed and the next address gets its turn.
void Channel::finishConnect()
{
	int err = 0;
	socklen_t len = sizeof err;
	if (getsockopt(fd_, SOL_SOCKET, SO_ERROR, &err, &len) == -1)
		err = errno;
	if (err == 0) {
		// The wake-up may have been for the previous attempt, whose socket
		// had the same number.
		sockaddr_storage peer;
		socklen_t peerLen = sizeof peer;
		if (getpeername(fd_, reinterpret_cast<sockaddr *>(&peer), &peerLen) == -1 &&
		    errno == ENOTCONN)
			return;
		status_ = Status::Handshake;
		lastActivity_ = Clock::now();
		return;
	}
	close(fd_);
	fd_ = -1;
	if (index_ + 1 < addresses_.size()) {
		index_++;
		tryConnect();
	} else {
		fail(std::string("cannot connect: ") + std::strerror(err));
	}
}

void Channel::onTick(Clock::time_point now)
{
	if (status_ != Status::Connecting || index_ + 1 >= addresses_.size() ||
	    now - lastActivity_ <= kAddressTimeout)
		return;
	close(fd_);
	fd_ = -1;
	index_++;
	tryConnect();
}

void Channel::onWritable()
{
	if (status_ == Status::Connecting)
		finishConnect();
	if (status_ == Status::Failed || status_ == Status::Connecting)
		return;
	flush();
}

void Channel::onReadable(FrameSink &sink)
{
	// Some systems report a failed connect as readable only.
	if (status_ == Status::Connecting) {
		finishConnect();
		if (status_ == Status::Handshake)
			flush();
		return;
	}
	if (status_ == Status::Failed)
		return;
	if (buffer_.empty())
		buffer_.resize(kReadChunk);
	ssize_t n;
	do
		n = recv(fd_, buffer_.data(), buffer_.size(), 0);
	while (n == -1 && errno == EINTR);
	if (n == -1) {
		if (errno != EAGAIN && errno != EWOULDBLOCK)
			fail(std::string("the connection broke: ") + std::strerror(errno));
		return;
	}
	if (n == 0) {
		fail(status_ == Status::Handshake ? "the server closed the connection during the login"
		                                  : "the server closed the connection");
		return;
	}
	lastActivity_ = Clock::now();
	link_.input(buffer_.data(), static_cast<std::size_t>(n), sink);
	if (status_ == Status::Failed)
		return;
	switch (link_.state()) {
	case Link::State::Failed:
		fail(link_.error());
		return;
	case Link::State::Open:
		status_ = Status::Open;
		break;
	case Link::State::Handshake:
		break;
	}
	flush();
}

} // namespace kdx
