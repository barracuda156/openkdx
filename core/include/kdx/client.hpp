#pragma once

#include <kdx/events.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

namespace kdx {

// Commands return at once; results arrive as events. All members may be
// called from one thread (the GUI's) while the implementation works on others.
class Client {
public:
	virtual ~Client() = default;

	virtual void connect(const std::string &host) = 0;
	virtual void disconnect() = 0;
	virtual void sendChat(const std::string &text) = 0;
	virtual void listDir(const std::string &path) = 0;
	virtual void download(const std::string &path) = 0;
	virtual void listNewsGroups() = 0;
	virtual void listNews(const std::string &group) = 0;
	virtual void readNews(const std::string &group, std::uint32_t id) = 0;

	// Readable while events are queued. Poll it, never read from it.
	virtual int notifyFd() const = 0;
	virtual bool poll(Event &out) = 0;
};

struct FakeOptions {
	std::chrono::milliseconds chatInterval{4000};
	std::chrono::milliseconds transferInterval{100};
};

std::unique_ptr<Client> makeFakeClient(const FakeOptions &options = {});

} // namespace kdx
