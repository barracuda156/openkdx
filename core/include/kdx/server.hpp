#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace kdx {

struct ServerConfig {
	std::string name = "openkdx server";
	std::string description;
	std::string hostname; // what the server calls itself; may be empty
	std::string greeting; // the welcome text, shown to each user after the login

	std::string bindAddress; // empty: every IPv4 interface
	std::uint16_t port = 10700; // 0: any free port, see Server::port()

	std::string shareRoot; // the folder whose contents are shared
	std::string dataDir;   // accounts, news and whatever else the server keeps
	// An alias or a link in the share may lead out of it.
	bool followOutsideLinks = false;

	unsigned maxConnections = 256; // logins and transfers together
	unsigned maxPerAddress = 16;
	unsigned maxTransfersPerUser = 8;
	// Seconds without a frame after which a login is dropped; 0 never.
	unsigned idleTimeout = 0;
};

// A KDX server. Everything happens on the thread that calls run().
class Server {
public:
	virtual ~Server() = default;

	// Reads what dataDir holds and opens the port. False with a sentence in
	// error when the server cannot run.
	virtual bool start(std::string &error) = 0;
	// The port that was opened.
	virtual std::uint16_t port() const = 0;
	// Serves until stop().
	virtual void run() = 0;
	// May be called from any thread and from a signal handler.
	virtual void stop() = 0;
};

// log receives one line for each thing worth telling the operator.
std::unique_ptr<Server> makeServer(const ServerConfig &config,
                                   std::function<void(const std::string &)> log = {});

} // namespace kdx
