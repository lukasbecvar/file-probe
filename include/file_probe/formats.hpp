#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
#include "file_probe/types.hpp"

namespace file_probe
{
    // Each inspector returns a ready-to-render section, or nothing when the file is not of that format / could not be parsed. Problems are appended to `warnings`.
    std::optional<Section> inspect_elf(const std::filesystem::path& path, std::vector<std::string>& warnings);
    std::optional<Section> inspect_zip(const std::filesystem::path& path, std::vector<std::string>& warnings);
    std::optional<Section> inspect_tar(const std::filesystem::path& path, std::vector<std::string>& warnings);
    std::optional<Section> inspect_gzip(const std::filesystem::path& path, std::vector<std::string>& warnings);
    std::optional<Section> inspect_pdf(const std::filesystem::path& path, std::vector<std::string>& warnings);
}
