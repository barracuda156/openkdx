#pragma once

#include <kdx/events.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kdx {

constexpr std::uint16_t kDefaultPort = 10700;
constexpr std::uint16_t kTrackerPort = 10800;

struct ConnectOptions {
	std::string host;
	std::uint16_t port = kDefaultPort;
	std::string login = "guest"; // 3 to 31 bytes
	std::string password;        // empty for the guest account
	std::string name;            // shown to other users; the login if empty
	// The peer is a tracker, not a server: there is no login, and of the
	// commands only the two tracker lists mean anything to it.
	bool tracker = false;
};

// Commands return at once; results arrive as events. All members may be
// called from one thread (the GUI's) while the implementation works on others.
class Client {
public:
	virtual ~Client() = default;

	virtual void connect(const ConnectOptions &options) = 0;
	virtual void disconnect() = 0;

	virtual void sendChat(const std::string &text) = 0;
	virtual void sendPrivateMessage(std::uint32_t userId, const std::string &text) = 0;

	virtual void listDir(const Path &folder) = 0;
	virtual void createFolder(const Path &parent, const std::string &name) = 0;
	virtual void rename(const Path &item, const std::string &newName) = 0;
	virtual void moveToTrash(const Path &parent, const std::vector<std::string> &names) = 0;
	virtual void move(const Path &parent, const std::vector<std::string> &names,
	                  const Path &destination) = 0;
	// Like move(), but the items stay and aliases to them appear in destination.
	virtual void alias(const Path &parent, const std::vector<std::string> &names,
	                   const Path &destination) = 0;
	// Answered with a FileInfo. An empty path asks about the shared volume.
	virtual void getInfo(const Path &item) = 0;

	// Both return the id that the TransferProgress events of the transfer
	// carry. A download is written to localFile, which is replaced when the
	// transfer completes; an upload goes into folder under the file's own name.
	virtual std::uint32_t download(const Path &file, const std::string &localFile) = 0;
	virtual std::uint32_t upload(const std::string &localFile, const Path &folder) = 0;
	virtual void cancelTransfer(std::uint32_t id) = 0;

	virtual void listNewsGroups() = 0;
	virtual void listNews(std::uint32_t groupId) = 0;
	virtual void readNews(std::uint32_t groupId, std::uint32_t id) = 0;
	virtual void postNews(std::uint32_t groupId, const std::string &title,
	                      const std::string &text) = 0;

	// On a connection to a tracker. Answered with a TrackerGroupList and a
	// TrackerServerList.
	virtual void listTrackerGroups() = 0;
	virtual void listTrackerServers(const std::string &group) = 0;

	// Readable while events are queued. Poll it, never read from it.
	virtual int notifyFd() const = 0;
	virtual bool poll(Event &out) = 0;
};

std::unique_ptr<Client> makeClient();

// "host", "host:port", "[v6 address]" or "[v6 address]:port" into the host
// and port of options. False, with options untouched, if the text is none
// of these. Without a port it is the usual one for what options.tracker says.
bool parseAddress(const std::string &text, ConnectOptions &options);
// The reverse, without the port when it is the usual one.
std::string formatAddress(const ConnectOptions &options);

// "/a/b" to {"a", "b"} and back, for display and for typing. A name that
// holds a slash cannot be written this way.
Path parsePath(const std::string &text);
std::string formatPath(const Path &path);

// A file or folder name from a server as UTF-8, for display. Names in listings
// and paths are the server's own bytes, and only those name the item to it.
std::string displayName(const std::string &remoteName);

// A name from a server made safe as the name of a local file: no folder
// separators, not "." or "..", never empty.
std::string localFileName(const std::string &remoteName);

} // namespace kdx
