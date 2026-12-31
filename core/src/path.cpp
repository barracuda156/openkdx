#include <kdx/client.hpp>

#include "bytes.hpp"

namespace kdx {

Path parsePath(const std::string &text)
{
	Path path;
	std::size_t start = 0;
	while (start <= text.size()) {
		std::size_t end = text.find('/', start);
		if (end == std::string::npos)
			end = text.size();
		if (end > start)
			path.push_back(text.substr(start, end - start));
		start = end + 1;
	}
	return path;
}

std::string formatPath(const Path &path)
{
	if (path.empty())
		return "/";
	std::string text;
	for (const std::string &name : path) {
		text += '/';
		text += name;
	}
	return text;
}

bool parseAddress(const std::string &text, ConnectOptions &options)
{
	std::string host;
	std::size_t colon;
	if (!text.empty() && text[0] == '[') {
		const std::size_t close = text.find(']');
		if (close == std::string::npos)
			return false;
		host = text.substr(1, close - 1);
		colon = close + 1;
		if (colon < text.size() && text[colon] != ':')
			return false;
	} else {
		colon = text.find(':');
		// More than one colon without brackets is a bare IPv6 address.
		if (colon != std::string::npos && text.find(':', colon + 1) != std::string::npos)
			colon = std::string::npos;
		host = text.substr(0, colon);
	}
	if (host.empty() || host.find_first_of(" \t\r\n") != std::string::npos)
		return false;
	std::uint16_t port = options.tracker ? kTrackerPort : kDefaultPort;
	if (colon < text.size()) {
		const std::string digits = text.substr(colon + 1);
		if (digits.empty() || digits.size() > 5 ||
		    digits.find_first_not_of("0123456789") != std::string::npos)
			return false;
		const unsigned long number = std::stoul(digits);
		if (number < 1 || number > 65535)
			return false;
		port = static_cast<std::uint16_t>(number);
	}
	options.host = host;
	options.port = port;
	return true;
}

std::string formatAddress(const ConnectOptions &options)
{
	const bool v6 = options.host.find(':') != std::string::npos;
	if (options.port == (options.tracker ? kTrackerPort : kDefaultPort))
		return options.host;
	return (v6 ? "[" + options.host + "]" : options.host) + ":" + std::to_string(options.port);
}

std::string displayName(const std::string &remoteName)
{
	return wireText(reinterpret_cast<const std::uint8_t *>(remoteName.data()), remoteName.size());
}

std::string localFileName(const std::string &remoteName)
{
	std::string name = displayName(remoteName);
	for (char &c : name) {
		const unsigned char u = static_cast<unsigned char>(c);
		if (u < 0x20 || u == 0x7f || c == '/' || c == '\\')
			c = '_';
	}
	if (name.empty() || name == "." || name == "..")
		return "download";
	return name;
}

} // namespace kdx
