#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace file_probe
{
    struct TextProbe
    {
        bool is_text = false;
        std::string encoding;
        bool has_bom = false;
    };

    struct TextStats
    {
        std::string encoding;
        bool has_bom = false;
        std::string line_endings;
        std::uint64_t lines = 0;
        std::uint64_t words = 0;
        std::uint64_t characters = 0;
        std::uint64_t longest_line = 0;
        std::uint64_t blank_lines = 0;
        bool trailing_newline = false;
        bool has_tabs = false;
        bool has_trailing_whitespace = false;
    };

    TextProbe probe_text(const unsigned char* data, std::size_t size);
    std::optional<TextStats> analyze_text(const std::filesystem::path& path, const TextProbe& probe);
}
