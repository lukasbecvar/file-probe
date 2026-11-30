#include <cmath>
#include "file_probe/types.hpp"
#include "file_probe/utils.hpp"

namespace file_probe {

    Section::Section(std::string section_key, std::string section_title)
        : key(std::move(section_key)), title(std::move(section_title)) {}

    bool Section::empty() const {
        return fields.empty() && children.empty() && items.empty();
    }

    Section& Section::add_string(const std::string& field_key, const std::string& label, const std::string& value) {
        fields.push_back({field_key, label, value, json_string(value), true});
        return *this;
    }

    Section& Section::add_uint(const std::string& field_key, const std::string& label, std::uint64_t value,
                               const std::optional<std::string>& display) {
        fields.push_back({field_key, label, display.value_or(std::to_string(value)), std::to_string(value), true});
        return *this;
    }

    Section& Section::add_int(const std::string& field_key, const std::string& label, std::int64_t value,
                              const std::optional<std::string>& display) {
        fields.push_back({field_key, label, display.value_or(std::to_string(value)), std::to_string(value), true});
        return *this;
    }

    Section& Section::add_real(const std::string& field_key, const std::string& label, double value,
                               const std::string& display) {
        std::string json = std::isfinite(value) ? format_fixed(value, 6) : "null";
        if (json != "null") {
            // Trim trailing zeros for a compact JSON number.
            while (json.size() > 1 && json.back() == '0') {
                json.pop_back();
            }
            if (json.back() == '.') {
                json.pop_back();
            }
        }
        fields.push_back({field_key, label, display, json, true});
        return *this;
    }

    Section& Section::add_bool(const std::string& field_key, const std::string& label, bool value) {
        fields.push_back({field_key, label, value ? "Yes" : "No", value ? "true" : "false", true});
        return *this;
    }

    Section& Section::add_list(const std::string& field_key, const std::string& label,
                               const std::vector<std::string>& values, const std::string& separator) {
        std::string json = "[";
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (i > 0) {
                json += ",";
            }
            json += json_string(values[i]);
        }
        json += "]";
        fields.push_back({field_key, label, values.empty() ? "-" : join(values, separator), json, true});
        return *this;
    }

    Section& Section::add_raw(const std::string& field_key, const std::string& label, const std::string& text,
                              const std::string& json_literal) {
        fields.push_back({field_key, label, text, json_literal, true});
        return *this;
    }

    Section& Section::add_json_only(const std::string& field_key, const std::string& json_literal) {
        fields.push_back({field_key, "", "", json_literal, false});
        return *this;
    }

    const Field* Section::find(const std::string& field_key) const {
        for (const auto& field : fields) {
            if (field.key == field_key) {
                return &field;
            }
        }
        return nullptr;
    }

    const Section* Report::find_section(const std::string& section_key) const {
        for (const auto& section : sections) {
            if (section.key == section_key) {
                return &section;
            }
        }
        return nullptr;
    }
}
