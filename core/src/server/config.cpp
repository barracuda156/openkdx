#include "config.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <map>

namespace kdx {
namespace srv {
namespace {

constexpr std::size_t kFileMax = 1024 * 1024;
constexpr std::size_t kGreetingFileMax = 65536;
constexpr std::size_t kTextMax = 255;

struct Failure {
	std::string text;
};

std::string where(const std::string &file, std::size_t line)
{
	return file + ":" + std::to_string(line) + ": ";
}

bool isBlank(char c)
{
	return c == ' ' || c == '\t';
}

std::string trim(const std::string &s)
{
	std::size_t a = 0, b = s.size();
	while (a < b && isBlank(s[a]))
		a++;
	while (b > a && isBlank(s[b - 1]))
		b--;
	return s.substr(a, b - a);
}

bool readWhole(const std::string &path, std::size_t limit, std::string &out, std::string &why)
{
	std::FILE *f = std::fopen(path.c_str(), "rb");
	if (!f) {
		why = std::strerror(errno);
		return false;
	}
	out.clear();
	char buf[8192];
	bool ok = true;
	for (;;) {
		const std::size_t n = std::fread(buf, 1, sizeof buf, f);
		out.append(buf, n);
		if (out.size() > limit) {
			why = "it is larger than " + std::to_string(limit) + " bytes";
			ok = false;
			break;
		}
		if (n < sizeof buf) {
			if (std::ferror(f)) {
				why = std::strerror(errno);
				ok = false;
			}
			break;
		}
	}
	std::fclose(f);
	return ok;
}

// Fills value from the text after "="; false with why when it is malformed.
bool parseValue(const std::string &raw, std::string &value, std::string &why)
{
	const std::string text = trim(raw);
	if (text.empty() || text[0] != '"') {
		value = text;
		return true;
	}
	value.clear();
	std::size_t i = 1;
	for (; i < text.size(); i++) {
		const char c = text[i];
		if (c == '"')
			break;
		if (c != '\\') {
			value += c;
			continue;
		}
		if (++i == text.size()) {
			why = "the quoted value is not closed";
			return false;
		}
		if (text[i] == 'n')
			value += '\n';
		else if (text[i] == '"' || text[i] == '\\')
			value += text[i];
		else {
			why = std::string("unknown escape \\") + text[i];
			return false;
		}
	}
	if (i >= text.size()) {
		why = "the quoted value is not closed";
		return false;
	}
	if (i + 1 != text.size()) {
		why = "text after the closing quote";
		return false;
	}
	return true;
}

bool parseNumber(const std::string &v, unsigned long lo, unsigned long hi, unsigned long &out)
{
	if (v.empty() || v.size() > 9)
		return false;
	unsigned long n = 0;
	for (const char c : v) {
		if (c < '0' || c > '9')
			return false;
		n = n * 10 + static_cast<unsigned long>(c - '0');
	}
	if (n < lo || n > hi)
		return false;
	out = n;
	return true;
}

std::string folderOf(const std::string &file)
{
	const std::size_t slash = file.rfind('/');
	if (slash == std::string::npos)
		return ".";
	return slash == 0 ? "/" : file.substr(0, slash);
}

std::string resolve(const std::string &folder, const std::string &path)
{
	if (path.empty() || path[0] == '/')
		return path;
	return folder == "/" ? "/" + path : folder + "/" + path;
}

std::string normalizeLines(const std::string &in)
{
	std::string out;
	out.reserve(in.size());
	for (std::size_t i = 0; i < in.size(); i++) {
		if (in[i] == '\r') {
			out += '\n';
			if (i + 1 < in.size() && in[i + 1] == '\n')
				i++;
		} else
			out += in[i];
	}
	return out;
}

void applyLine(const std::string &folder, const std::string &key, const std::string &value,
               ServerConfig &c, std::string &greetingFile)
{
	auto text = [&](std::string &field) {
		if (value.size() > kTextMax)
			throw Failure{key + " is longer than 255 bytes"};
		field = value;
	};
	auto number = [&](unsigned long lo, unsigned long hi) {
		unsigned long n = 0;
		if (!parseNumber(value, lo, hi, n))
			throw Failure{key + " must be a number from " + std::to_string(lo) + " to " +
			              std::to_string(hi)};
		return n;
	};
	if (key == "name")
		text(c.name);
	else if (key == "description")
		text(c.description);
	else if (key == "hostname")
		text(c.hostname);
	else if (key == "greeting")
		c.greeting = value;
	else if (key == "greeting_file")
		greetingFile = resolve(folder, value);
	else if (key == "bind")
		c.bindAddress = value;
	else if (key == "port")
		c.port = static_cast<std::uint16_t>(number(1, 65535));
	else if (key == "share")
		c.shareRoot = resolve(folder, value);
	else if (key == "data")
		c.dataDir = resolve(folder, value);
	else if (key == "follow_outside_links") {
		if (value != "yes" && value != "no")
			throw Failure{key + " must be yes or no"};
		c.followOutsideLinks = value == "yes";
	} else if (key == "max_connections")
		c.maxConnections = static_cast<unsigned>(number(1, 100000));
	else if (key == "max_per_address")
		c.maxPerAddress = static_cast<unsigned>(number(1, 100000));
	else if (key == "max_transfers_per_user")
		c.maxTransfersPerUser = static_cast<unsigned>(number(1, 1000));
	else if (key == "idle_timeout")
		c.idleTimeout = static_cast<unsigned>(number(0, 86400000));
	else
		throw Failure{"unknown key " + key};
}

} // namespace

bool loadConfig(const std::string &file, ServerConfig &config, std::string &error)
{
	std::string body, why;
	if (!readWhole(file, kFileMax, body, why)) {
		error = file + ": cannot read the configuration file: " + why;
		return false;
	}
	const std::string folder = folderOf(file);
	ServerConfig result = config;
	std::map<std::string, std::size_t> seen;
	std::string greetingFile;
	std::size_t greetingLine = 0, greetingFileLine = 0;

	std::size_t line = 0, pos = 0;
	try {
		while (pos < body.size()) {
			line++;
			std::size_t end = body.find('\n', pos);
			if (end == std::string::npos)
				end = body.size();
			std::string text = body.substr(pos, end - pos);
			pos = end + 1;
			if (!text.empty() && text.back() == '\r')
				text.pop_back();
			const std::string t = trim(text);
			if (t.empty() || t[0] == '#')
				continue;
			const std::size_t eq = text.find('=');
			if (eq == std::string::npos)
				throw Failure{"expected key = value"};
			const std::string key = trim(text.substr(0, eq));
			std::string value, problem;
			if (!parseValue(text.substr(eq + 1), value, problem))
				throw Failure{problem};
			if (seen.count(key))
				throw Failure{"key " + key + " given twice, first on line " +
				              std::to_string(seen[key])};
			applyLine(folder, key, value, result, greetingFile);
			seen[key] = line;
			if (key == "greeting")
				greetingLine = line;
			else if (key == "greeting_file") {
				greetingFileLine = line;
				if (greetingLine)
					throw Failure{"greeting_file and greeting together"};
			}
			if (key == "greeting" && greetingFileLine)
				throw Failure{"greeting and greeting_file together"};
		}
		if (greetingFileLine) {
			line = greetingFileLine;
			std::string content;
			if (!readWhole(greetingFile, kGreetingFileMax, content, why))
				throw Failure{"cannot read " + greetingFile + ": " + why};
			result.greeting = normalizeLines(content);
		}
	} catch (const Failure &f) {
		error = where(file, line) + f.text;
		return false;
	}
	config = result;
	return true;
}

} // namespace srv
} // namespace kdx
