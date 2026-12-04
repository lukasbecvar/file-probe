#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace file_probe
{
    enum class ColorMode { Auto, Always, Never };

    struct HashSelection {
        bool md5 = false;
        bool sha1 = false;
        bool sha256 = true;
        bool any() const { return md5 || sha1 || sha256; }
    };

    struct Options {
        bool valid = true;
        bool show_help = false;
        bool show_version = false;
        bool json_output = false;
        bool json_pretty = false;
        bool content_analysis = true;
        bool extended = false;      // show every section, not only the basic overview
        bool hash_explicit = false; // --hash / --no-hash given on the command line
        ColorMode color = ColorMode::Auto;
        HashSelection hashes;
        std::optional<std::string> verify;
        std::size_t top_count = 5;
        std::optional<std::size_t> max_depth;
        std::vector<std::string> paths;
        std::string error_message;
    };

    // A single reported value. `text` is the human-readable rendering, `json` is a ready-to-emit JSON literal (string, number, bool, null).
    struct Field {
        std::string key;
        std::string label;
        std::string text;
        std::string json;
        bool text_visible = true;
    };

    // A titled group of fields. Children become nested JSON objects, items become a JSON array stored under `list_key`.
    struct Section {
        std::string key;
        std::string title;
        std::vector<Field> fields;
        std::vector<Section> children;
        std::string list_key;
        std::string list_title;
        std::vector<Section> items;
        Section() = default;
        Section(std::string section_key, std::string section_title);
        bool empty() const;
        Section& add_string(const std::string& key, const std::string& label, const std::string& value);
        Section& add_uint(const std::string& key, const std::string& label, std::uint64_t value, const std::optional<std::string>& display = std::nullopt);
        Section& add_int(const std::string& key, const std::string& label, std::int64_t value, const std::optional<std::string>& display = std::nullopt);
        Section& add_real(const std::string& key, const std::string& label, double value, const std::string& display);
        Section& add_bool(const std::string& key, const std::string& label, bool value);
        Section& add_list(const std::string& key, const std::string& label, const std::vector<std::string>& values, const std::string& separator = ", ");
        Section& add_raw(const std::string& key, const std::string& label, const std::string& text, const std::string& json_literal);
        Section& add_json_only(const std::string& key, const std::string& json_literal);
        const Field* find(const std::string& key) const;
    };

    struct Report {
        std::filesystem::path input_path;
        std::filesystem::path absolute_path;
        bool exists = false;
        bool is_symlink = false;
        std::string type = "Unknown";
        std::optional<std::string> error;
        std::optional<bool> verify_ok;
        std::vector<Section> sections;
        std::vector<std::string> warnings;
        const Section* find_section(const std::string& key) const;
    };
}
