#pragma once
#include <filesystem>
#include <string>
#include <vector>
#include "file_probe/types.hpp"

namespace file_probe
{
    // recursively summarises a directory without following symlinks
    Section directory_section(const std::filesystem::path& path, const Options& options, std::vector<std::string>& warnings);
}
