#pragma once

#include <kdx/server.hpp>

#include <string>

namespace kdx {
namespace srv {

// Reads a configuration file into config, which keeps its value for every
// key the file does not name. False with a sentence in error, which names
// the file and the line, when the file cannot be read or is not well formed.
bool loadConfig(const std::string &file, ServerConfig &config, std::string &error);

} // namespace srv
} // namespace kdx
