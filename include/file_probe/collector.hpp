#pragma once
#include <filesystem>
#include "file_probe/types.hpp"

namespace file_probe
{
    Report collect_report(const std::filesystem::path& path, const Options& options);
}
