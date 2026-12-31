#pragma once

// A small KDX server that runs inside a test process, for driving the real
// client: one thread accepts, one thread serves each connection.

#include "bytes.hpp"
#include "cipher.hpp"
#include "files.hpp"
#include "frame.hpp"
#include "handshake.hpp"
#include "messages.hpp"
#include "news.hpp"
#include "tracker.hpp"

#include <kdx/events.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace kdxtest {

using kdx::Bytes;
using kdx::FrameHeader;
using kdx::MasterKey;
using kdx::Path;
using kdx::View;
using kdx::Writer;
namespace hs = kdx::hs;
namespace op = kdx::proto::op;

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

inline bool sendAll(int fd, const std::uint8_t *p, std::size_t n)
{
	while (n) {
		const ssize_t k = ::send(fd, p, n, kSendFlags);
		if (k > 0) {
			p += k;
			n -= static_cast<std::size_t>(k);
			continue;
		}
		if (k == -1 && errno == EINTR)
			continue;
		return false;
	}
	return true;
}

inline bool recvAll(int fd, std::uint8_t *p, std::size_t n)
{
	while (n) {
		const ssize_t k = ::recv(fd, p, n, 0);
		if (k > 0) {
			p += k;
			n -= static_cast<std::size_t>(k);
			continue;
		}
		if (k == -1 && errno == EINTR)
			continue;
		return false;
	}
	return true;
}

// Reads and forgets until the peer is gone.
inline void drain(int fd)
{
	std::uint8_t sink[4096];
	for (;;) {
		const ssize_t k = ::recv(fd, sink, sizeof sink, 0);
		if (k > 0 || (k == -1 && errno == EINTR))
			continue;
		return;
	}
}

// The same bytes for the same seed on every machine.
inline Bytes pattern(std::size_t n, std::uint32_t seed)
{
	Bytes out(n);
	std::uint32_t x = seed * 2654435761u + 0x9e3779b9u;
	for (std::size_t i = 0; i < n; i++) {
		x = x * 1664525u + 1013904223u;
		out[i] = static_cast<std::uint8_t>(x >> 24);
	}
	return out;
}

inline void pad4(Writer &w) { w.zeros(kdx::round4(w.size()) - w.size()); }

inline std::string textAt(View v, std::size_t off, std::size_t n)
{
	return std::string(reinterpret_cast<const char *>(v.data()) + off, n);
}

// A path block at off, which moves past it.
inline std::optional<Path> readPath(View v, std::size_t &off)
{
	const auto count = v.u16(off);
	if (!count)
		return std::nullopt;
	std::size_t at = off + 2;
	Path path;
	for (unsigned i = 0; i < *count; i++) {
		const auto len = v.u8(at + 2);
		if (!len || !v.has(at + 3, *len))
			return std::nullopt;
		path.push_back(textAt(v, at + 3, *len));
		at += 3 + *len;
	}
	off = at;
	return path;
}

inline Bytes errorPayload(std::uint16_t major, std::uint16_t minor, std::uint32_t opcode)
{
	Writer w;
	w.u16(major);
	w.u16(minor);
	w.u32(opcode);
	if (major != 0 || minor != 0)
		w.zeros(16);
	return w.take();
}

struct Node {
	bool dir = false;
	Bytes data;
	std::uint64_t size = 0;
	std::int64_t modified = 0;
	bool hollow = false; // listed with its size, breaks off soon
	Bytes fork;
};

struct NewsItem {
	std::uint32_t id = 0;
	std::string title;
	std::string from;
	std::string login;
	std::string body;
	std::int64_t posted = 0;
};

struct Frame {
	FrameHeader header;
	Bytes payload;
};

// Whole frames off a blocking socket.
class FrameReader final : private kdx::FrameSink {
public:
	FrameReader(int fd, const kdx::Cipher &cipher) : fd_(fd), decoder_(cipher), buffer_(65536) {}

	// False once the peer is gone or the stream cannot be followed.
	bool next(Frame &out)
	{
		while (ready_.empty()) {
			if (broken_)
				return false;
			const ssize_t n = ::recv(fd_, buffer_.data(), buffer_.size(), 0);
			if (n == -1 && errno == EINTR)
				continue;
			if (n <= 0)
				return false;
			if (!decoder_.feed(buffer_.data(), static_cast<std::size_t>(n), *this))
				broken_ = true;
		}
		out = std::move(ready_.front());
		ready_.pop_front();
		return true;
	}
	bool broken() const { return broken_; }

private:
	bool frameHeader(const FrameHeader &header) override
	{
		if (header.length > (16u << 20))
			return false;
		current_.header = header;
		current_.payload.clear();
		return true;
	}
	bool frameBody(const std::uint8_t *data, std::size_t size, bool last) override
	{
		current_.payload.insert(current_.payload.end(), data, data + size);
		if (last)
			ready_.push_back(std::move(current_));
		return true;
	}

	int fd_;
	kdx::FrameDecoder decoder_;
	Bytes buffer_;
	Frame current_;
	std::deque<Frame> ready_;
	bool broken_ = false;
};

class TestServer {
public:
	enum class Misbehave {
		None,
		Silent,    // accepts and never answers
		Garbage,   // answers the opener with 36 random bytes
		HugeFrame, // after the login, a frame that declares more than 64 MB
	};

	struct Upload {
		Bytes data; // the file as stored
		std::uint64_t declared = 0;
		std::uint64_t offset = 0;      // where the data went on
		std::uint64_t frameLength = 0; // of the 417 that carried the data
		std::int64_t modified = 0;
	};

	static constexpr const char *kName = "Test Server";
	static constexpr const char *kDescription = "in-process server for the client test";
	static constexpr const char *kHostname = "kdx.test.invalid";

	TestServer()
	{
		accounts_["guest"] = "";
		const Bytes key = pattern(32, 4242);
		std::copy(key.begin(), key.end(), transferKey_.begin());

		listen_ = ::socket(AF_INET, SOCK_STREAM, 0);
		require(listen_ != -1, "socket");
		int on = 1;
		::setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		a.sin_port = 0;
		require(::bind(listen_, reinterpret_cast<const sockaddr *>(&a), sizeof a) == 0, "bind");
		require(::listen(listen_, 64) == 0, "listen");
		socklen_t len = sizeof a;
		require(::getsockname(listen_, reinterpret_cast<sockaddr *>(&a), &len) == 0,
		        "getsockname");
		port_ = ntohs(a.sin_port);
		transferListen_ = ::socket(AF_INET, SOCK_STREAM, 0);
		require(transferListen_ != -1, "socket");
		a.sin_port = 0;
		require(::bind(transferListen_, reinterpret_cast<const sockaddr *>(&a), sizeof a) == 0,
		        "bind");
		require(::listen(transferListen_, 64) == 0, "listen");
		require(::getsockname(transferListen_, reinterpret_cast<sockaddr *>(&a), &len) == 0,
		        "getsockname");
		transferPort_ = ntohs(a.sin_port);
		require(::pipe(wake_) == 0, "pipe");
		acceptThread_ = std::thread([this] { acceptLoop(); });
	}

	~TestServer()
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			stopping_ = true;
		}
		cv_.notify_all();
		const char byte = 1;
		while (::write(wake_[1], &byte, 1) == -1 && errno == EINTR)
			;
		acceptThread_.join();
		for (const auto &c : conns_)
			::shutdown(c->fd, SHUT_RDWR);
		for (const auto &c : conns_)
			c->thread.join();
		for (const auto &c : conns_)
			::close(c->fd);
		::close(listen_);
		::close(transferListen_);
		::close(wake_[0]);
		::close(wake_[1]);
	}

	TestServer(const TestServer &) = delete;
	TestServer &operator=(const TestServer &) = delete;

	std::uint16_t port() const { return port_; }
	// Open from the start, but clients hear of it only from announcePort().
	std::uint16_t transferPort() const { return transferPort_; }

	// Setting up.

	void addAccount(const std::string &login, const std::string &password)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		accounts_[login] = password;
	}
	void addFolder(const Path &path, std::int64_t modified)
	{
		Node n;
		n.dir = true;
		n.modified = modified;
		put(path, std::move(n));
	}
	void addFile(const Path &path, Bytes data, std::int64_t modified)
	{
		Node n;
		n.size = data.size();
		n.data = std::move(data);
		n.modified = modified;
		put(path, std::move(n));
	}
	void addHollowFile(const Path &path, std::uint64_t size, std::int64_t modified)
	{
		Node n;
		n.size = size;
		n.modified = modified;
		n.hollow = true;
		put(path, std::move(n));
	}
	void addForkedFile(const Path &path, Bytes data, Bytes fork, std::int64_t modified)
	{
		Node n;
		n.size = data.size();
		n.data = std::move(data);
		n.fork = std::move(fork);
		n.modified = modified;
		put(path, std::move(n));
	}
	// The first part of a file whose upload is to be resumed.
	void addPartial(const Path &path, Bytes held)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		partials_[path] = std::move(held);
	}
	void addNewsGroup(std::uint32_t id, const std::string &name, const std::string &description)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		Group g;
		g.id = id;
		g.name = name;
		g.description = description;
		groups_.push_back(std::move(g));
	}
	void addNews(std::uint32_t group, const NewsItem &item)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (Group *g = findGroup(group))
			g->items.push_back(item);
	}

	void setMisbehave(Misbehave m)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		misbehave_ = m;
	}
	// Answers a request that has a data reply with 0/0 first.
	void setAckBeforeData(bool on)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		ackBeforeData_ = on;
	}
	// Sends the root's list unasked before every list it is asked for.
	struct Listed {
		std::string name;
		std::string description;
		std::uint32_t address = 0;
		std::uint16_t port = 0;
		std::uint16_t users = 0;
		std::int64_t online = 0;
	};
	// Makes this a tracker: a caller without a login is let in with the guest
	// key and may ask for these groups. A group called "garbage" answers with
	// bytes that are no list.
	void setTracker(std::vector<std::pair<std::string, std::vector<Listed>>> groups)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		tracker_ = true;
		trackerGroups_ = std::move(groups);
	}
	void setGreeting(const std::string &text)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		greeting_ = text;
	}

	void setUnaskedLists(bool on)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		unaskedLists_ = on;
	}
	void setServerInfoDelay(std::chrono::milliseconds delay)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		infoDelay_ = delay;
	}
	void announcePort(std::uint16_t port)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		announcedPort_ = port;
	}
	// What becomes of a second request on a transfer connection.
	enum class Reuse { Serve, HangUp, Refuse };
	void setReuse(Reuse how)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		reuse_ = how;
	}
	// Leave out the frame for the resource fork.
	void setNoForkFrame(bool on)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		noForkFrame_ = on;
	}
	void setRefuseTransfers(bool on)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		refuseTransfers_ = on;
	}

	// Downloads that start from now on stop after this many bytes of the file
	// until release(); 0 lets them run.
	void pauseDownloads(std::uint64_t afterBytes)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		pauseAt_ = afterBytes;
	}
	// Uploads that start from now on stop after the 416 until release().
	void pauseUploads(bool on)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		pauseUploads_ = on;
	}
	// Lets the paused transfers go on, or with abort hangs up on them.
	void release(bool abort = false)
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if (abort)
				aborted_.push_back(releases_);
			releases_++;
		}
		cv_.notify_all();
	}
	// Until this many transfers wait for the next release().
	bool waitPaused(int count)
	{
		return waitUntil([&] { return paused_[releases_] >= count; });
	}
	bool waitConnections(int count)
	{
		return waitUntil([&] { return connections_ >= count; });
	}
	bool waitSessions(int count)
	{
		return waitUntil([&] { return static_cast<int>(sessions_.size()) == count; });
	}
	bool waitChatters(int count)
	{
		return waitUntil([&] {
			return std::count_if(sessions_.begin(), sessions_.end(),
			                     [](const auto &s) { return s->inChat; }) == count;
		});
	}

	// Ends login sessions from the server's side: one user's, or all of them.
	void closeSessions(std::uint32_t userId = 0)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for (const auto &s : sessions_)
			if (userId == 0 || s->id == userId)
				::shutdown(s->conn->fd, SHUT_RDWR);
	}

	// Looking at what happened.

	int connections()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return connections_;
	}
	int paused()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return paused_[releases_];
	}
	int transfersAtPort()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return transfersAtPort_;
	}
	int transferConnections()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return transfers_;
	}
	int requests(std::uint32_t type)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const auto it = requests_.find(type);
		return it == requests_.end() ? 0 : it->second;
	}
	bool exists(const Path &path)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return tree_.count(path) != 0;
	}
	std::optional<Upload> upload(const Path &path)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const auto it = uploads_.find(path);
		if (it == uploads_.end())
			return std::nullopt;
		return it->second;
	}
	std::optional<NewsItem> news(std::uint32_t group, std::uint32_t id)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (Group *g = findGroup(group))
			for (const NewsItem &m : g->items)
				if (m.id == id)
					return m;
		return std::nullopt;
	}
	// What a listing of the folder should show, in the order it is sent.
	std::vector<kdx::DirEntry> listing(const Path &folder)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		std::vector<kdx::DirEntry> out;
		forChildren(folder, [&](const Path &path, const Node &n) {
			kdx::DirEntry e;
			e.name = path.back();
			e.isDir = n.dir;
			e.size = n.dir ? 0 : n.size;
			e.modified = n.modified;
			out.push_back(std::move(e));
		});
		return out;
	}
	// Anything the client sent that a server would not expect.
	std::vector<std::string> problems()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return problems_;
	}

private:
	struct Conn {
		int fd = -1;
		std::thread thread;
		std::mutex writeMutex;
		std::unique_ptr<kdx::Cipher> cipher;
		std::uint32_t nextRef = 0x70000000; // under writeMutex
	};

	struct Session {
		std::uint32_t id = 0;
		std::string login;
		std::shared_ptr<Conn> conn;
		// Under the server's mutex.
		std::string name;
		std::uint8_t fg[3] = {0, 0, 0};
		std::uint8_t bg[3] = {0, 0, 0};
		Bytes icon;
		bool identified = false;
		bool inChat = false;
	};

	struct Group {
		std::uint32_t id = 0;
		std::string name;
		std::string description;
		std::vector<NewsItem> items;
	};

	using Code = std::pair<std::uint16_t, std::uint16_t>;
	static constexpr Code kOk{0, 0};
	static constexpr Code kNoFile{3, 103};
	static constexpr Code kNoFolder{3, 104};
	static constexpr Code kDenied{1, 20};

	static void require(bool ok, const char *what)
	{
		if (!ok) {
			std::fprintf(stderr, "test server: %s failed: %s\n", what, std::strerror(errno));
			std::exit(1);
		}
	}

	template <class Pred> bool waitUntil(Pred pred)
	{
		std::unique_lock<std::mutex> lock(mutex_);
		return cv_.wait_for(lock, std::chrono::seconds(5), pred);
	}

	void problem(const std::string &what)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		problems_.push_back(what);
	}

	void put(const Path &path, Node n)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		tree_[path] = std::move(n);
	}

	// The tree. The caller holds the mutex.

	static bool under(const Path &path, const Path &prefix)
	{
		return path.size() >= prefix.size() &&
		       std::equal(prefix.begin(), prefix.end(), path.begin());
	}

	bool isFolder(const Path &path) const
	{
		if (path.empty())
			return true;
		const auto it = tree_.find(path);
		return it != tree_.end() && it->second.dir;
	}

	template <class F> void forChildren(const Path &folder, F f) const
	{
		auto it = folder.empty() ? tree_.begin() : tree_.upper_bound(folder);
		for (; it != tree_.end() && under(it->first, folder); ++it)
			if (it->first.size() == folder.size() + 1)
				f(it->first, it->second);
	}

	// An item and everything in it.
	void moveTree(const Path &from, const Path &to)
	{
		std::vector<std::pair<Path, Node>> moved;
		for (auto it = tree_.lower_bound(from); it != tree_.end() && under(it->first, from);) {
			Path p = to;
			p.insert(p.end(), it->first.begin() + static_cast<std::ptrdiff_t>(from.size()),
			         it->first.end());
			moved.emplace_back(std::move(p), std::move(it->second));
			it = tree_.erase(it);
		}
		for (auto &m : moved)
			tree_[m.first] = std::move(m.second);
	}

	void removeTree(const Path &item)
	{
		for (auto it = tree_.lower_bound(item); it != tree_.end() && under(it->first, item);)
			it = tree_.erase(it);
	}

	Group *findGroup(std::uint32_t id)
	{
		for (Group &g : groups_)
			if (g.id == id)
				return &g;
		return nullptr;
	}

	// Records.

	static Bytes fileRecord(const std::string &name, const Node &n, const std::string &tag = "")
	{
		Writer w(0x38);
		w.setU64(0x00, n.dir ? 4096 : n.size);
		w.setU64(0x08, kdx::unixSecondsToKdx(n.modified));
		w.setU64(0x10, kdx::unixSecondsToKdx(n.modified));
		w.setU32(0x20, n.dir ? 2 : 1);
		if (n.dir)
			w.setU32(0x2c, 0xffff);
		w.setU8(0x34, n.dir ? 3 : 0x10);
		w.setU8(0x35, static_cast<std::uint8_t>(name.size()));
		w.setU8(0x36, static_cast<std::uint8_t>(tag.size()));
		w.str(name);
		w.str(tag);
		pad4(w);
		return w.take();
	}

	Bytes fileList(const Path &folder) const
	{
		Writer w(4);
		std::uint32_t count = 0;
		forChildren(folder, [&](const Path &path, const Node &n) {
			w.raw(fileRecord(path.back(), n));
			count++;
		});
		w.setU32(0, count);
		return w.take();
	}

	static Bytes garbageList(const std::string &which)
	{
		Node ok;
		ok.size = 7;
		Writer w;
		if (which == "garbage-tail") {
			w.u32(2);
			w.raw(fileRecord("ok.txt", ok));
			Writer bad(0x38);
			bad.setU8(0x35, 200);
			bad.zeros(10);
			w.raw(bad.bytes());
		} else if (which == "garbage-only") {
			w.u32(1);
			Writer bad(0x38);
			bad.setU8(0x35, 255);
			bad.setU8(0x36, 255);
			bad.setU8(0x37, 255);
			bad.zeros(3);
			w.raw(bad.bytes());
		} else if (which == "garbage-count") {
			w.u32(1000000);
		} else if (which == "garbage-none") {
			// Nothing: what the vendor's server sends for an empty folder.
		} else if (which == "garbage-many") {
			w.u32(0xffffffffu);
			w.raw(fileRecord("ok.txt", ok));
		} else {
			w.u16(1);
		}
		return w.take();
	}

	static Bytes userRecord(const Session &s)
	{
		Writer w(0x1c);
		w.setU32(0x00, s.id);
		w.setU16(0x0c, static_cast<std::uint16_t>(s.icon.size()));
		w.setRaw(0x0e, s.fg, 3);
		w.setRaw(0x11, s.bg, 3);
		w.setU16(0x18, static_cast<std::uint16_t>(s.name.size()));
		w.raw(s.icon);
		w.str(s.name);
		pad4(w);
		return w.take();
	}

	static Bytes serverInfo(const MasterKey &key, std::uint16_t transferPort, std::uint32_t userId)
	{
		const std::string strings[] = {kName, kDescription, kHostname};
		Writer w(0x4c);
		w.setRaw(0x00, key.data(), key.size());
		w.setU32(0x20, transferPort);
		w.setU32(0x24, userId);
		w.setU16(0x28, 0x0654);
		w.setU32(0x44, 2);
		for (std::size_t i = 0; i < 3; i++) {
			w.setU8(0x48 + i, static_cast<std::uint8_t>(strings[i].size()));
			w.str(strings[i]);
		}
		return w.take();
	}

	Bytes groupList() const
	{
		Writer w;
		w.u32(static_cast<std::uint32_t>(groups_.size()));
		for (const Group &g : groups_) {
			std::int64_t latest = 0;
			for (const NewsItem &m : g.items)
				latest = std::max(latest, m.posted);
			Writer r(0x18);
			r.setU64(0x00, latest ? kdx::unixSecondsToKdx(latest) : 0);
			r.setU32(0x08, g.id);
			r.setU16(0x10, static_cast<std::uint16_t>(g.items.size()));
			r.setU8(0x16, static_cast<std::uint8_t>(g.name.size()));
			r.setU8(0x17, static_cast<std::uint8_t>(g.description.size()));
			r.str(g.name);
			r.str(g.description);
			pad4(r);
			w.raw(r.bytes());
		}
		return w.take();
	}

	static Bytes newsRecord(std::uint32_t group, const NewsItem &m)
	{
		Writer r(0x20);
		r.setU64(0x00, kdx::unixSecondsToKdx(m.posted));
		r.setU32(0x08, group);
		r.setU32(0x0c, m.id);
		r.setU16(0x18, static_cast<std::uint16_t>(m.body.size()));
		r.setU8(0x1c, static_cast<std::uint8_t>(m.from.size()));
		r.setU8(0x1d, static_cast<std::uint8_t>(m.login.size()));
		r.setU8(0x1e, static_cast<std::uint8_t>(m.title.size()));
		r.str(m.from);
		r.str(m.login);
		r.str(m.title);
		r.str(m.body);
		pad4(r);
		return r.take();
	}

	static Bytes newsList(const Group &g)
	{
		Writer w(0x10);
		w.setU32(0x00, g.id);
		w.setU32(0x04, 7);
		w.setU32(0x0c, static_cast<std::uint32_t>(g.items.size()));
		for (const NewsItem &m : g.items)
			w.raw(newsRecord(g.id, m));
		return w.take();
	}

	// Sending.

	static bool sendFrame(Conn &c, std::uint32_t ref, std::uint32_t type, std::uint16_t counter,
	                      const Bytes &payload)
	{
		FrameHeader h;
		h.ref = ref;
		h.type = type;
		h.counter = counter;
		std::lock_guard<std::mutex> lock(c.writeMutex);
		const Bytes wire = kdx::encodeFrame(*c.cipher, h, payload.data(), payload.size());
		return sendAll(c.fd, wire.data(), wire.size());
	}

	static bool reply(Conn &c, const Frame &to, std::uint32_t type, const Bytes &payload)
	{
		return sendFrame(c, to.header.ref, type, kdx::kReplyCounter, payload);
	}

	static bool push(Conn &c, std::uint32_t type, const Bytes &payload)
	{
		std::uint32_t ref;
		{
			std::lock_guard<std::mutex> lock(c.writeMutex);
			ref = ++c.nextRef;
		}
		return sendFrame(c, ref, type, 0, payload);
	}

	static bool answer(Conn &c, const Frame &to, Code code)
	{
		return reply(c, to, op::kError, errorPayload(code.first, code.second, to.header.type));
	}

	// Connections.

	void acceptLoop()
	{
		for (;;) {
			pollfd fds[3] = {
			    {listen_, POLLIN, 0}, {wake_[0], POLLIN, 0}, {transferListen_, POLLIN, 0}};
			if (::poll(fds, 3, -1) == -1) {
				if (errno == EINTR)
					continue;
				return;
			}
			if (fds[1].revents != 0)
				return;
			const bool atPort = (fds[2].revents & POLLIN) != 0;
			if (!atPort && (fds[0].revents & POLLIN) == 0)
				continue;
			const int fd = ::accept(atPort ? transferListen_ : listen_, nullptr, nullptr);
			if (fd == -1)
				continue;
			::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) & ~O_NONBLOCK);
			int on = 1;
#ifdef SO_NOSIGPIPE
			::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
			::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
			const auto c = std::make_shared<Conn>();
			c->fd = fd;
			std::lock_guard<std::mutex> lock(mutex_);
			const unsigned number = static_cast<unsigned>(connections_++);
			transfersAtPort_ += atPort;
			conns_.push_back(c);
			c->thread = std::thread([this, c, number] {
				serve(c, number);
				::shutdown(c->fd, SHUT_RDWR);
			});
			cv_.notify_all();
		}
	}

	void serve(const std::shared_ptr<Conn> &c, unsigned number)
	{
		Misbehave mode;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			mode = misbehave_;
		}
		if (mode == Misbehave::Silent) {
			drain(c->fd);
			return;
		}
		if (mode == Misbehave::Garbage) {
			const Bytes junk = garbageChallenge();
			sendAll(c->fd, junk.data(), junk.size());
			drain(c->fd);
			return;
		}

		std::uint8_t head[hs::kOpenerBase];
		if (!recvAll(c->fd, head, sizeof head))
			return;
		const auto rest = hs::openerRestLen(head);
		if (!rest) {
			problem("the first bytes are not an opener");
			return;
		}
		Bytes opener(head, head + sizeof head);
		opener.resize(sizeof head + *rest);
		if (!recvAll(c->fd, opener.data() + sizeof head, *rest))
			return;
		hs::unscramble(opener.data(), opener.size());
		const auto o = hs::parseOpener(opener.data(), opener.size());
		if (!o) {
			problem("an opener that cannot be read");
			return;
		}

		std::optional<MasterKey> key;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if (o->userId != 0) {
				transfers_++;
				for (const auto &s : sessions_)
					if (s->id == o->userId && !refuseTransfers_)
						key = transferKey_;
			} else {
				const auto it = accounts_.find(o->login);
				if (it != accounts_.end())
					key = kdx::masterKey(it->second);
				else if (tracker_ && o->login.empty())
					key = kdx::kGuestKey;
			}
		}

		const Bytes w = pattern(12, number + 1000);
		const hs::Words words = {kdx::loadBe32(&w[0]), kdx::loadBe32(&w[4]),
		                         kdx::loadBe32(&w[8])};
		const std::size_t positions[] = {0, 517, 1234, hs::storyPosMax()};
		const std::size_t storyPos = positions[number % 4];
		auto challenge = hs::buildChallenge(hs::kVersionServer, words, storyPos);
		hs::scramble(challenge.data(), challenge.size(), 0x4000 + number);
		if (!sendAll(c->fd, challenge.data(), challenge.size()))
			return;
		std::uint8_t token[hs::kTokenLen];
		if (!recvAll(c->fd, token, sizeof token))
			return;
		hs::unscramble(token, sizeof token);
		if (token[40] != hs::kSubtypeToken)
			problem("a token without the token subtype");
		if (key) {
			const kdx::Cipher check(*key);
			if (hs::checkToken(token, *key, check, words, storyPos) != hs::TokenCheck::Ok)
				key.reset();
		}
		if (!key) {
			auto refusal = hs::buildRefusal(hs::kVersionServer);
			hs::scramble(refusal.data(), refusal.size(), 0x5000 + number);
			sendAll(c->fd, refusal.data(), refusal.size());
			return;
		}
		c->cipher = std::make_unique<kdx::Cipher>(*key);
		auto accept = hs::buildToken(*key, *c->cipher, o->words, o->demand);
		hs::scrambleToken(accept.data(), accept.size());
		if (!sendAll(c->fd, accept.data(), accept.size()))
			return;
		if (o->userId != 0)
			serveTransfer(*c);
		else
			serveSession(c, o->login);
	}

	static Bytes garbageChallenge() { return pattern(hs::kChallengeLen, 31337); }

	void count(std::uint32_t type)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		requests_[type]++;
	}

	// The login connection.

	void serveSession(const std::shared_ptr<Conn> &c, const std::string &login)
	{
		const auto s = std::make_shared<Session>();
		s->login = login;
		s->conn = c;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			s->id = nextUserId_++;
			sessions_.push_back(s);
		}
		cv_.notify_all();

		if (login.empty()) {
			std::string greet;
			{
				std::lock_guard<std::mutex> lock(mutex_);
				greet = greeting_;
			}
			if (!greet.empty()) {
				Writer w(4);
				w.str(greet);
				push(*c, op::kServerGreeting, w.take());
			}
		}

		FrameReader reader(c->fd, *c->cipher);
		Frame f;
		while (reader.next(f)) {
			count(f.header.type);
			if (f.header.counter != 0)
				problem("a request with counter " + std::to_string(f.header.counter));
			if (!handle(*s, f))
				break;
		}
		if (reader.broken())
			problem("a session stream that cannot be decoded");

		std::vector<std::shared_ptr<Conn>> others;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			sessions_.erase(std::remove(sessions_.begin(), sessions_.end(), s), sessions_.end());
			for (const auto &o : sessions_)
				if (o->identified)
					others.push_back(o->conn);
		}
		cv_.notify_all();
		Writer w;
		w.u32(s->id);
		w.u32(0x07000000);
		for (const auto &o : others)
			push(*o, op::kUserDeparted, w.bytes());
	}

	bool handle(Session &s, const Frame &f)
	{
		Conn &c = *s.conn;
		const View p(f.payload);
		switch (f.header.type) {
		case op::kSetIdentity:
			return onIdentity(s, f);
		case op::kJoinChat: {
			if (p.u32(0) != std::optional<std::uint32_t>(kdx::proto::kPublicChat))
				problem("join chat for another chat");
			std::lock_guard<std::mutex> lock(mutex_);
			s.inChat = true;
		}
			cv_.notify_all();
			return answer(c, f, kOk);
		case op::kSendChatText:
			return onChat(s, f);
		case op::kSendPrivateMessage:
			return onPrivateMessage(s, f);
		case op::kPing:
			return reply(c, f, op::kPong, Bytes());
		case op::kGetFileList:
			return onList(c, f);
		case op::kCreateFolder:
			return answer(c, f, createFolder(p));
		case op::kSetFileInfo:
			return answer(c, f, rename(p));
		case op::kMoveToTrash:
			return answer(c, f, trash(p));
		case op::kMove:
			return answer(c, f, move(p, false));
		case op::kCreateAlias:
			return answer(c, f, move(p, true));
		case op::kGetFileInfo:
			return onInfo(c, f);
		case op::kGetNewsgroupList:
		case op::kGetNewsMessages:
		case op::kGetNewsMessage:
			return onNewsRead(c, f);
		case op::kPostNewsMessage:
			return onPost(s, f);
		case kdx::proto::op::kGetTrackerGroups:
			return reply(c, f, kdx::proto::op::kTrackerGroups, trackerGroupList());
		case kdx::proto::op::kGetTrackerServers:
			return reply(c, f, kdx::proto::op::kTrackerServers, trackerServerList(p));
		default:
			problem("unexpected request " + std::to_string(f.header.type));
			return answer(c, f, Code(1, 4));
		}
	}

	Bytes trackerGroupList()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		Writer w;
		w.u32(static_cast<std::uint32_t>(trackerGroups_.size()));
		for (const auto &[name, servers] : trackerGroups_) {
			Writer r(0x08);
			r.setU16(0x00, static_cast<std::uint16_t>(servers.size()));
			r.setU8(0x06, static_cast<std::uint8_t>(name.size()));
			r.str(name);
			r.zeros(kdx::round4(r.size()) - r.size());
			w.raw(r.bytes());
		}
		return w.take();
	}

	Bytes trackerServerList(View p)
	{
		const std::size_t length = p.u8(2).value_or(0);
		const auto text = p.sub(4, length);
		if (!text || p.size() != 4 + length) {
			problem("a malformed 702");
			return Bytes();
		}
		const std::string group(reinterpret_cast<const char *>(text->data()), length);
		if (group == "garbage")
			return Bytes(7, 0xee);
		std::lock_guard<std::mutex> lock(mutex_);
		for (const auto &[name, servers] : trackerGroups_) {
			if (name != group || servers.empty())
				continue;
			Writer w;
			w.u32(static_cast<std::uint32_t>(servers.size()));
			for (const Listed &l : servers) {
				Writer r(0x22);
				r.setU64(0x00, kdx::unixSecondsToKdx(l.online));
				r.setU16(0x10, l.users);
				r.setU8(0x19, static_cast<std::uint8_t>(l.name.size()));
				r.setU8(0x1a, static_cast<std::uint8_t>(l.description.size()));
				r.setU32(0x1c, l.address);
				r.setU16(0x20, l.port);
				r.str(l.name);
				r.str(l.description);
				r.zeros(kdx::round4(r.size()) - r.size());
				w.raw(r.bytes());
			}
			return w.take();
		}
		return Bytes();
	}

	bool onIdentity(Session &s, const Frame &f)
	{
		Conn &c = *s.conn;
		const View p(f.payload);
		const auto iconLen = p.u16(0x0c);
		const auto nameLen = p.u16(0x18);
		if (!iconLen || !nameLen || !p.has(0x1c + std::size_t(*iconLen), *nameLen)) {
			problem("a malformed 100");
			return answer(c, f, kDenied);
		}
		const std::string name = textAt(p, 0x1c + std::size_t(*iconLen), *nameLen);
		Bytes mine, list;
		std::vector<std::shared_ptr<Conn>> others;
		bool first;
		MasterKey key;
		std::chrono::milliseconds delay;
		Misbehave mode;
		std::string greet;
		std::uint16_t transferPort;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			s.name = name;
			std::memcpy(s.fg, p.data() + 0x0e, 3);
			std::memcpy(s.bg, p.data() + 0x11, 3);
			s.icon.assign(p.data() + 0x1c, p.data() + 0x1c + *iconLen);
			first = !s.identified;
			s.identified = true;
			mine = userRecord(s);
			for (const auto &o : sessions_) {
				if (!o->identified)
					continue;
				const Bytes r = userRecord(*o);
				list.insert(list.end(), r.begin(), r.end());
				if (o.get() != &s)
					others.push_back(o->conn);
			}
			key = transferKey_;
			transferPort = announcedPort_;
			delay = infoDelay_;
			mode = misbehave_;
			greet = greeting_;
		}
		if (!answer(c, f, kOk))
			return false;
		if (!first) {
			for (const auto &o : others)
				push(*o, op::kUserChanged, mine);
			return true;
		}
		if (!push(c, op::kUserList, list))
			return false;
		for (const auto &o : others)
			push(*o, op::kUserJoined, mine);
		if (delay.count() > 0)
			std::this_thread::sleep_for(delay);
		if (!push(c, op::kServerInfo, serverInfo(key, transferPort, s.id)))
			return false;
		if (!greet.empty()) {
			Writer w(4);
			w.str(greet);
			if (!push(c, op::kServerGreeting, w.take()))
				return false;
		}
		if (mode == Misbehave::HugeFrame) {
			FrameHeader h;
			h.ref = 0x66666666;
			h.type = op::kUserList;
			h.length = (64u << 20) + 16;
			std::uint8_t block[kdx::kFrameHeaderLen];
			kdx::encodeFrameHeader(*c.cipher, h, block);
			const Bytes body = pattern(4096, 9);
			std::lock_guard<std::mutex> lock(c.writeMutex);
			return sendAll(c.fd, block, sizeof block) && sendAll(c.fd, body.data(), body.size());
		}
		return true;
	}

	bool onChat(Session &s, const Frame &f)
	{
		const View p(f.payload);
		const auto chat = p.u32(0);
		if (!chat || p.size() < 12) {
			problem("a malformed 207");
			return answer(*s.conn, f, kDenied);
		}
		Writer w;
		w.u32(*chat);
		w.u32(s.id);
		w.u32(0);
		w.raw(p.data() + 12, p.size() - 12);
		std::vector<std::shared_ptr<Conn>> targets;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			for (const auto &o : sessions_)
				if (o->inChat)
					targets.push_back(o->conn);
		}
		for (const auto &t : targets)
			push(*t, op::kRecvChatText, w.bytes());
		return answer(*s.conn, f, kOk);
	}

	bool onPrivateMessage(Session &s, const Frame &f)
	{
		const View p(f.payload);
		const auto target = p.u32(0);
		if (!target || p.size() < 16) {
			problem("a malformed 300");
			return answer(*s.conn, f, kDenied);
		}
		std::shared_ptr<Conn> to;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			for (const auto &o : sessions_)
				if (o->id == *target && o->identified)
					to = o->conn;
		}
		if (!to)
			return answer(*s.conn, f, kDenied);
		Writer w(16);
		w.setU32(0, s.id);
		w.raw(p.data() + 16, p.size() - 16);
		push(*to, op::kPrivateMessageIn, w.bytes());
		return answer(*s.conn, f, kOk);
	}

	bool onList(Conn &c, const Frame &f)
	{
		const View p(f.payload);
		Path path;
		if (!p.empty()) {
			std::size_t off = 0;
			const auto r = readPath(p, off);
			if (!r || off != p.size() || r->empty()) {
				problem("a malformed 400");
				return answer(c, f, kNoFolder);
			}
			path = *r;
		}
		if (path.size() == 1 && path[0].compare(0, 8, "garbage-") == 0)
			return reply(c, f, op::kFileList, garbageList(path[0]));
		Bytes list, unasked;
		bool found, ackFirst;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			found = isFolder(path);
			if (found)
				list = fileList(path);
			if (unaskedLists_)
				unasked = fileList(Path());
			ackFirst = ackBeforeData_;
		}
		if (!unasked.empty() && !push(c, op::kFileList, unasked))
			return false;
		if (!found)
			return answer(c, f, kNoFolder);
		if (ackFirst && !answer(c, f, kOk))
			return false;
		return reply(c, f, op::kFileList, list);
	}

	Code malformed(std::uint32_t type)
	{
		problem("a malformed " + std::to_string(type));
		return kDenied;
	}

	Code createFolder(View p)
	{
		const auto blockLen = p.u16(0x14);
		const auto nameLen = p.u8(0x16);
		if (!blockLen || !nameLen || !p.has(0x18, *nameLen))
			return malformed(op::kCreateFolder);
		const std::string name = textAt(p, 0x18, *nameLen);
		std::size_t off = 0x18 + std::size_t(*nameLen);
		const std::size_t blockAt = off;
		const auto parent = readPath(p, off);
		if (!parent || off - blockAt != *blockLen || off != p.size() || name.empty())
			return malformed(op::kCreateFolder);
		const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
		std::lock_guard<std::mutex> lock(mutex_);
		if (!isFolder(*parent))
			return kNoFolder;
		Path item = *parent;
		item.push_back(name);
		if (tree_.count(item))
			return kDenied;
		Node n;
		n.dir = true;
		n.modified = now;
		tree_[item] = n;
		return kOk;
	}

	Code rename(View p)
	{
		const auto kind = p.u32(0x28);
		const auto blockLen = p.u16(0x2e);
		const auto nameLen = p.u8(0x31);
		if (!kind || !blockLen || !nameLen || p.size() < 0x34)
			return malformed(op::kSetFileInfo);
		std::size_t off = 0x34;
		const auto item = readPath(p, off);
		if (!item || off - 0x34 != *blockLen || off + *nameLen != p.size() || *kind != 1)
			return malformed(op::kSetFileInfo);
		const std::string newName = textAt(p, off, *nameLen);
		std::lock_guard<std::mutex> lock(mutex_);
		if (item->empty() || !tree_.count(*item))
			return kNoFile;
		Path to = *item;
		to.back() = newName;
		if (newName.empty() || tree_.count(to))
			return kDenied;
		moveTree(*item, to);
		return kOk;
	}

	Code trash(View p)
	{
		std::size_t off = 0;
		const auto parent = readPath(p, off);
		const auto names = parent ? readPath(p, off) : std::nullopt;
		if (!names || off != p.size() || names->empty())
			return malformed(op::kMoveToTrash);
		std::lock_guard<std::mutex> lock(mutex_);
		for (const std::string &name : *names) {
			Path item = *parent;
			item.push_back(name);
			if (!tree_.count(item))
				return kNoFile;
		}
		for (const std::string &name : *names) {
			Path item = *parent;
			item.push_back(name);
			removeTree(item);
		}
		return kOk;
	}

	bool onInfo(Conn &c, const Frame &f)
	{
		const View p(f.payload);
		Path path;
		if (!p.empty()) {
			std::size_t off = 0;
			const auto r = readPath(p, off);
			if (!r || off != p.size() || r->empty()) {
				problem("a malformed 409");
				return answer(c, f, kDenied);
			}
			path = *r;
		}
		if (path == Path{"garbage-info"})
			return reply(c, f, op::kFileInfo, Bytes(5, 0));
		Bytes record;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			Node volume;
			volume.dir = true;
			const auto it = tree_.find(path);
			if (!path.empty() && it == tree_.end())
				return answer(c, f, kNoFile);
			const Node &n = path.empty() ? volume : it->second;
			record = fileRecord(path.empty() ? "Default" : path.back(), n,
			                    n.dir ? "folder" : "text/plain");
		}
		return reply(c, f, op::kFileInfo, record);
	}

	// With alias the items stay where they are as well.
	Code move(View p, bool alias)
	{
		std::size_t off = 0;
		const auto dest = readPath(p, off);
		const auto parent = dest ? readPath(p, off) : std::nullopt;
		const auto names = parent ? readPath(p, off) : std::nullopt;
		if (!names || off != p.size() || names->empty())
			return malformed(alias ? op::kCreateAlias : op::kMove);
		std::lock_guard<std::mutex> lock(mutex_);
		if (!isFolder(*dest))
			return kNoFolder;
		for (const std::string &name : *names) {
			Path from = *parent, to = *dest;
			from.push_back(name);
			to.push_back(name);
			if (!tree_.count(from))
				return kNoFile;
			if (under(*dest, from) || tree_.count(to))
				return kDenied;
		}
		for (const std::string &name : *names) {
			Path from = *parent, to = *dest;
			from.push_back(name);
			to.push_back(name);
			if (alias)
				tree_[to] = tree_[from];
			else
				moveTree(from, to);
		}
		return kOk;
	}

	bool onNewsRead(Conn &c, const Frame &f)
	{
		const View p(f.payload);
		Bytes out;
		std::uint32_t type = 0;
		bool ackFirst;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			ackFirst = ackBeforeData_;
			if (f.header.type == op::kGetNewsgroupList) {
				out = groupList();
				type = op::kNewsgroupList;
			} else if (f.header.type == op::kGetNewsMessages) {
				const auto id = p.u32(0);
				if (Group *g = id ? findGroup(*id) : nullptr) {
					out = newsList(*g);
					type = op::kNewsMessages;
				}
			} else {
				const auto id = p.u32(0);
				const auto message = p.u32(4);
				if (Group *g = id && message ? findGroup(*id) : nullptr)
					for (const NewsItem &m : g->items)
						if (m.id == *message) {
							out = newsRecord(g->id, m);
							type = op::kNewsMessage;
						}
			}
		}
		if (type == 0)
			return answer(c, f, f.header.type == op::kGetNewsMessage ? kNoFile : kDenied);
		if (ackFirst && !answer(c, f, kOk))
			return false;
		return reply(c, f, type, out);
	}

	bool onPost(Session &s, const Frame &f)
	{
		const View p(f.payload);
		const auto group = p.u32(0);
		const auto bodyLen = p.u16(0x0c);
		const auto titleLen = p.u8(0x0e);
		if (!group || !bodyLen || !titleLen ||
		    0x10 + std::size_t(*titleLen) + *bodyLen != p.size())
			return answer(*s.conn, f, malformed(op::kPostNewsMessage));
		NewsItem m;
		m.title = textAt(p, 0x10, *titleLen);
		m.body = textAt(p, 0x10 + std::size_t(*titleLen), *bodyLen);
		m.posted = static_cast<std::int64_t>(std::time(nullptr));
		Writer notice;
		std::vector<std::shared_ptr<Conn>> targets;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			Group *g = findGroup(*group);
			if (!g)
				return answer(*s.conn, f, kDenied);
			m.from = s.name;
			m.login = s.login;
			for (const NewsItem &old : g->items)
				m.id = std::max(m.id, old.id);
			m.id++;
			g->items.push_back(m);
			notice.u32(g->id);
			notice.u32(m.id);
			notice.u32(static_cast<std::uint32_t>(g->items.size()));
			for (const auto &o : sessions_)
				if (o->identified)
					targets.push_back(o->conn);
		}
		if (!answer(*s.conn, f, kOk))
			return false;
		for (const auto &t : targets)
			push(*t, op::kNewsMessagePosted, notice.bytes());
		return true;
	}

	// A transfer connection: one file after another.

	void serveTransfer(Conn &c)
	{
		FrameReader reader(c.fd, *c.cipher);
		Frame f;
		bool served = false;
		const auto reuse = [this] {
			std::lock_guard<std::mutex> lock(mutex_);
			return reuse_;
		};
		while (reader.next(f)) {
			count(f.header.type);
			if (served && reuse() == Reuse::Refuse) {
				answer(c, f, Code(1, 3));
				continue;
			}
			served = true;
			if (f.header.type == op::kDownload) {
				if (!serveDownload(c, f))
					return;
			} else if (f.header.type == op::kUpload) {
				if (!serveUpload(c, reader, f))
					return;
			} else {
				problem("request " + std::to_string(f.header.type) + " on a transfer connection");
				answer(c, f, Code(1, 4));
			}
			if (reuse() == Reuse::HangUp)
				return;
		}
		if (reader.broken())
			problem("a transfer stream that cannot be decoded");
	}

	// False when the server hangs up in the middle.
	bool serveDownload(Conn &c, const Frame &f)
	{
		const View p(f.payload);
		std::size_t off = 24;
		const auto path = p.size() >= 24 ? readPath(p, off) : std::nullopt;
		if (!path || off != p.size() || path->empty()) {
			problem("a malformed 412");
			answer(c, f, kNoFile);
			return true;
		}
		// All ones: the resource fork is not wanted.
		const bool withFork = *p.u64(8) == 0;
		if (*p.u64(0) != 0 || (!withFork && *p.u64(8) != ~std::uint64_t(0)) || p.data()[0x17] != 0)
			problem("a 412 with an unexpected header");
		Node node;
		bool found = false;
		std::uint64_t pauseAt;
		bool noForkFrame;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			const auto it = tree_.find(*path);
			if (it != tree_.end() && !it->second.dir) {
				node = it->second;
				found = true;
			}
			pauseAt = pauseAt_;
			noForkFrame = noForkFrame_;
		}
		if (!found) {
			answer(c, f, kNoFile);
			return true;
		}
		const std::string &name = path->back();
		const std::string mime = kdx::proto::kDefaultMime;
		Writer w(0x4c);
		w.setU64(0x00, node.size);
		w.setU64(0x08, node.fork.size());
		w.setU64(0x18, kdx::unixSecondsToKdx(node.modified));
		w.setU64(0x20, kdx::unixSecondsToKdx(node.modified));
		w.setU32(0x30, 1);
		w.setU8(0x48, static_cast<std::uint8_t>(name.size()));
		w.setU8(0x49, static_cast<std::uint8_t>(mime.size()));
		w.str(name);
		w.str(mime);
		if (!reply(c, f, op::kDownloadReply, w.bytes()))
			return true;
		if (node.hollow)
			node.data = pattern(100000, 1);

		FrameHeader h;
		h.ref = f.header.ref;
		h.type = op::kDownloadData;
		h.counter = kdx::kReplyCounter;
		h.length = node.size;
		std::uint8_t block[kdx::kFrameHeaderLen];
		kdx::encodeFrameHeader(*c.cipher, h, block);
		if (!sendAll(c.fd, block, sizeof block))
			return true;
		kdx::FrameBodyEncoder body(*c.cipher, h.ref, node.size);
		Bytes wire;
		std::size_t sent = 0;
		bool paused = pauseAt == 0;
		while (sent < node.data.size()) {
			std::size_t n = std::min<std::size_t>(65536, node.data.size() - sent);
			if (!paused && pauseAt > sent && pauseAt - sent < n)
				n = static_cast<std::size_t>(pauseAt - sent);
			wire.clear();
			body.add(node.data.data() + sent, n, wire);
			if (!sendAll(c.fd, wire.data(), wire.size()))
				return true;
			sent += n;
			if (!paused && sent >= pauseAt) {
				paused = true;
				if (!pause())
					return false;
			}
		}
		if (node.hollow)
			return false;
		if (!noForkFrame)
			push(c, op::kDownloadData, withFork ? node.fork : Bytes());
		return true;
	}

	bool pause()
	{
		std::unique_lock<std::mutex> lock(mutex_);
		const unsigned gen = releases_;
		paused_[gen]++;
		cv_.notify_all();
		cv_.wait(lock, [&] { return releases_ != gen || stopping_; });
		return !stopping_ && std::find(aborted_.begin(), aborted_.end(), gen) == aborted_.end();
	}

	bool serveUpload(Conn &c, FrameReader &reader, const Frame &f)
	{
		const View p(f.payload);
		if (p.size() < 0x4c) {
			problem("a short 415");
			return false;
		}
		const std::uint64_t size = *p.u64(0x00);
		const std::uint64_t modified = *p.u64(0x20);
		const std::size_t blockLen = *p.u16(0x46);
		std::size_t off = 0x4c;
		std::string name;
		for (std::size_t i = 0; i < 4; i++) {
			const std::size_t n = p.data()[0x48 + i];
			if (!p.has(off, n)) {
				problem("a 415 whose strings run past its end");
				return false;
			}
			if (i == 0)
				name = textAt(p, off, n);
			off += n;
		}
		const std::size_t blockAt = off;
		const auto folder = readPath(p, off);
		if (!folder || off - blockAt != blockLen || off != p.size() || name.empty() ||
		    *p.u32(0x30) != 1) {
			problem("a malformed 415");
			answer(c, f, kDenied);
			return true;
		}
		Path target = *folder;
		target.push_back(name);
		Code code = kOk;
		Bytes held;
		bool hold;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if (!isFolder(*folder))
				code = kNoFolder;
			else if (*folder == Path{"readonly"})
				code = kDenied;
			else if (const auto it = partials_.find(target); it != partials_.end())
				held = it->second;
			hold = pauseUploads_;
		}
		if (code != kOk) {
			answer(c, f, code);
			return true;
		}
		Writer ready(24);
		ready.setU64(0x00, held.size());
		ready.setU64(0x08, ~std::uint64_t(0));
		if (!reply(c, f, op::kUploadReady, ready.bytes()))
			return false;
		if (hold && !pause())
			return false;
		if (held.size() < size)
			held.resize(held.size() - held.size() % kdx::proto::kResumeUnit);

		Frame data, end;
		if (!reader.next(data))
			return false;
		if (data.header.type != op::kUploadData) {
			problem("frame " + std::to_string(data.header.type) + " instead of the 417");
			return false;
		}
		if (!reader.next(end))
			return false;
		if (end.header.type != op::kUploadData || !end.payload.empty()) {
			problem("frame " + std::to_string(end.header.type) + " of " +
			        std::to_string(end.payload.size()) + " bytes instead of the empty 417");
			return false;
		}
		Upload u;
		u.declared = size;
		u.offset = held.size();
		u.frameLength = data.payload.size();
		u.modified = kdx::kdxToUnixSeconds(modified);
		u.data = std::move(held);
		u.data.insert(u.data.end(), data.payload.begin(), data.payload.end());
		if (u.data.size() != size)
			problem("an upload of " + std::to_string(u.data.size()) + " bytes declared as " +
			        std::to_string(size));
		{
			std::lock_guard<std::mutex> lock(mutex_);
			Node n;
			n.data = u.data;
			n.size = u.data.size();
			n.modified = u.modified;
			tree_[target] = std::move(n);
			uploads_[target] = std::move(u);
			partials_.erase(target);
		}
		return push(c, op::kUploadDone, Bytes());
	}

	int listen_ = -1;
	int transferListen_ = -1;
	int wake_[2] = {-1, -1};
	std::uint16_t port_ = 0;
	std::uint16_t transferPort_ = 0;
	std::uint16_t announcedPort_ = 0;
	int transfersAtPort_ = 0;
	Reuse reuse_ = Reuse::Serve;
	bool noForkFrame_ = false;
	std::thread acceptThread_;

	std::mutex mutex_;
	std::condition_variable cv_;
	bool stopping_ = false;
	std::vector<std::shared_ptr<Conn>> conns_;
	std::vector<std::shared_ptr<Session>> sessions_;
	std::uint32_t nextUserId_ = 101;
	int connections_ = 0;
	int transfers_ = 0;
	std::map<std::uint32_t, int> requests_;
	std::vector<std::string> problems_;

	std::map<std::string, std::string> accounts_;
	MasterKey transferKey_{};
	Misbehave misbehave_ = Misbehave::None;
	bool ackBeforeData_ = false;
	bool unaskedLists_ = false;
	std::string greeting_;
	bool tracker_ = false;
	std::vector<std::pair<std::string, std::vector<Listed>>> trackerGroups_;
	bool refuseTransfers_ = false;
	std::chrono::milliseconds infoDelay_{0};
	std::uint64_t pauseAt_ = 0;
	bool pauseUploads_ = false;
	unsigned releases_ = 0;
	std::map<unsigned, int> paused_; // by the release they wait for
	std::vector<unsigned> aborted_;

	std::map<Path, Node> tree_;
	std::map<Path, Bytes> partials_;
	std::map<Path, Upload> uploads_;
	std::vector<Group> groups_;
};

} // namespace kdxtest
