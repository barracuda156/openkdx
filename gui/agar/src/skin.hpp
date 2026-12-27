#pragma once

#include <string>

// The assets directory next to the executable, else the installed one.
std::string defaultAssetsDir();

// Call between AG_InitCore() and creating windows.
bool loadSkin(const std::string &assetsDir);
