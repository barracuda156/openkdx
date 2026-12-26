#include "skin.hpp"

#include "agar.hpp"

#include <climits>
#include <cstdint>
#include <cstdlib>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

static std::string executablePath()
{
	char path[PATH_MAX];
#ifdef __APPLE__
	char raw[PATH_MAX];
	std::uint32_t size = sizeof(raw);
	if (_NSGetExecutablePath(raw, &size) == 0 && realpath(raw, path) != nullptr)
		return path;
#else
	const ssize_t n = readlink("/proc/self/exe", path, sizeof(path));
	if (n > 0)
		return std::string(path, static_cast<std::size_t>(n));
#endif
	return "./kdx-agar";
}

std::string defaultAssetsDir()
{
	const std::string exe = executablePath();
	return exe.substr(0, exe.rfind('/')) + "/assets";
}

bool loadSkin(const std::string &assetsDir)
{
	AG_ConfigAddPathS(AG_CONFIG_PATH_FONTS, (assetsDir + "/fonts").c_str());
	return AG_LoadStyleSheet(nullptr, (assetsDir + "/kdx.css").c_str()) != nullptr;
}
