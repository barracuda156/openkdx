#pragma once

#include "agar.hpp"

#include <cstdint>
#include <vector>

enum class FileIcon { Folder, UploadFolder, DropBox, File };

constexpr int kFileIconSide = 16;

// New surfaces for the caller. An alias has an arrow at the bottom left.
AG_Surface *makeFileIcon(FileIcon kind, bool alias);
// kdx::User::icon as a surface, or nullptr for an empty or malformed one.
AG_Surface *makeUserIcon(const std::vector<std::uint32_t> &pixels);
