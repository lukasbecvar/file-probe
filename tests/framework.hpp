#pragma once
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include <unistd.h>
#include "file_probe/types.hpp"

namespace test
{
    struct TestCase
    {
        std::string name;
        std::string file;
        std::function<void()> fn;
    };

    inline int failures = 0;
    inline int checks = 0;
    inline int skipped = 0;
    inline bool current_skipped = false;

    inline std::vector<TestCase>& registry()
    {
        static std::vector<TestCase> tests;
        return tests;
    }

    struct Register
    {
        Register(const char* name, const char* file, std::function<void()> fn)
        {
            registry().push_back({name, file, std::move(fn)});
        }
    };

    template <typename T> std::string printable(const T& value)
    {
        std::ostringstream out;
        out << value;
        return out.str();
    }

    template <typename A, typename B> void check_equal(const A& actual, const B& expected, const char* expr, const char* file, int line)
    {
        ++checks;
        if (!(actual == expected))
        {
            ++failures;
            std::cerr << "      FAIL " << file << ":" << line << ": " << expr << "\n        actual:   " << printable(actual) << "\n        expected: " << printable(expected) << "\n";
        }
    }

    inline void check_true(bool value, const char* expr, const char* file, int line)
    {
        ++checks;
        if (!value)
        {
            ++failures;
            std::cerr << "      FAIL " << file << ":" << line << ": " << expr << "\n";
        }
    }

    inline void check_contains(const std::string& haystack, const std::string& needle, const char* expr, const char* file, int line)
    {
        ++checks;
        if (haystack.find(needle) == std::string::npos)
        {
            ++failures;
            std::cerr << "      FAIL " << file << ":" << line << ": " << expr << "\n        text:     " << haystack.substr(0, 400) << "\n        missing:  " << needle << "\n";
        }
    }

    inline std::filesystem::path temp_dir()
    {
        static const std::filesystem::path dir = []
        {
            auto path = std::filesystem::temp_directory_path() / ("file-probe-tests-" + std::to_string(getpid()));
            std::filesystem::create_directories(path);
            return path;
        }();
        return dir;
    }

    inline std::filesystem::path write_file(const std::string& name, const std::string& content)
    {
        const auto path = temp_dir() / name;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary | std::ios::trunc) << content;
        return path;
    }

    inline std::filesystem::path write_bytes(const std::string& name, const std::vector<unsigned char>& bytes)
    {
        return write_file(name, std::string(bytes.begin(), bytes.end()));
    }

    struct Bytes
    {
        std::vector<unsigned char> data;
        Bytes& u8(unsigned value) { data.push_back(static_cast<unsigned char>(value)); return *this; }
        Bytes& u16(unsigned value) { u8(value & 0xFF); return u8((value >> 8) & 0xFF); }
        Bytes& u32(std::uint32_t value) { u16(value & 0xFFFF); return u16(value >> 16); }
        Bytes& u16be(unsigned value) { u8((value >> 8) & 0xFF); return u8(value & 0xFF); }
        Bytes& u32be(std::uint32_t value) { u16be(value >> 16); return u16be(value & 0xFFFF); }
        Bytes& str(const std::string& text) { data.insert(data.end(), text.begin(), text.end()); return *this; }
        Bytes& raw(const void* bytes, std::size_t length)
        {
            const auto* p = static_cast<const unsigned char*>(bytes);
            data.insert(data.end(), p, p + length);
            return *this;
        }
        Bytes& fill(std::size_t count, unsigned value = 0) { data.insert(data.end(), count, static_cast<unsigned char>(value)); return *this; }
        Bytes& append(const Bytes& other) { data.insert(data.end(), other.data.begin(), other.data.end()); return *this; }
        std::size_t size() const { return data.size(); }
        std::string string() const { return std::string(data.begin(), data.end()); }
    };

    inline const file_probe::Field* find_field(const file_probe::Report& report, const std::string& section, const std::string& key)
    {
        const auto* found = report.find_section(section);
        return found ? found->find(key) : nullptr;
    }

    inline const file_probe::Field* find_field(const file_probe::Section& section, const std::string& key)
    {
        return section.find(key);
    }

    inline std::string field_json(const file_probe::Report& report, const std::string& section, const std::string& key)
    {
        const auto* field = find_field(report, section, key);
        return field ? field->json : "<missing " + section + "." + key + ">";
    }

    inline std::string field_text(const file_probe::Report& report, const std::string& section, const std::string& key)
    {
        const auto* field = find_field(report, section, key);
        return field ? field->text : "<missing " + section + "." + key + ">";
    }

    inline bool has_warning(const std::vector<std::string>& warnings, const std::string& needle)
    {
        for (const auto& warning : warnings)
        {
            if (warning.find(needle) != std::string::npos) return true;
        }
        return false;
    }

    inline const file_probe::Section* find_child(const file_probe::Section& section, const std::string& key)
    {
        for (const auto& child : section.children)
        {
            if (child.key == key) return &child;
        }
        return nullptr;
    }

    class JsonValidator
    {
        public:
            explicit JsonValidator(const std::string& text) : s_(text) {}
            bool valid() {
                skip_ws();
                if (!value()) return false;
                skip_ws();
                return pos_ == s_.size();
            }

        private:
            void skip_ws()
            {
                while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\n' || s_[pos_] == '\r' || s_[pos_] == '\t')) ++pos_;
            }

            bool literal(const char* word)
            {
                const std::size_t length = std::strlen(word);
                if (s_.compare(pos_, length, word) != 0) return false;
                pos_ += length;
                return true;
            }

            bool string()
            {
                if (pos_ >= s_.size() || s_[pos_] != '"') return false;
                ++pos_;
                while (pos_ < s_.size())
                {
                    const unsigned char c = static_cast<unsigned char>(s_[pos_]);
                    if (c == '"') { ++pos_; return true; }
                    if (c < 0x20) return false;
                    if (c == '\\')
                    {
                        ++pos_;
                        if (pos_ >= s_.size()) return false;
                        const char e = s_[pos_];
                        if (e == 'u')
                        {
                            for (int i = 1; i <= 4; ++i)
                            {
                                if (pos_ + i >= s_.size() || !std::isxdigit(static_cast<unsigned char>(s_[pos_ + i]))) return false;
                            }
                            pos_ += 4;
                        }
                        else if (std::strchr("\"\\/bfnrt", e) == nullptr)
                        {
                            return false;
                        }
                    }
                    ++pos_;
                }
                return false;
            }

            bool number()
            {
                const std::size_t start = pos_;
                if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
                if (pos_ >= s_.size()) return false;
                if (s_[pos_] == '0')
                {
                    ++pos_;
                }
                else if (std::isdigit(static_cast<unsigned char>(s_[pos_])))
                {
                    while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
                }
                else
                {
                    return false;
                }
                if (pos_ < s_.size() && s_[pos_] == '.')
                {
                    ++pos_;
                    if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
                    while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
                }
                if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E'))
                {
                    ++pos_;
                    if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
                    if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
                    while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
                }
                return pos_ > start;
            }

            bool value()
            {
                if (++depth_ > 200) return false;
                skip_ws();
                bool ok = false;
                if (pos_ >= s_.size()) ok = false;
                else if (s_[pos_] == '{') ok = object();
                else if (s_[pos_] == '[') ok = array();
                else if (s_[pos_] == '"') ok = string();
                else if (s_[pos_] == 't') ok = literal("true");
                else if (s_[pos_] == 'f') ok = literal("false");
                else if (s_[pos_] == 'n') ok = literal("null");
                else ok = number();
                --depth_;
                return ok;
            }

            bool object()
            {
                ++pos_;
                skip_ws();
                if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
                while (true)
                {
                    skip_ws();
                    if (!string()) return false;
                    skip_ws();
                    if (pos_ >= s_.size() || s_[pos_] != ':') return false;
                    ++pos_;
                    if (!value()) return false;
                    skip_ws();
                    if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
                    if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
                    return false;
                }
            }

            bool array()
            {
                ++pos_;
                skip_ws();
                if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
                while (true)
                {
                    if (!value()) return false;
                    skip_ws();
                    if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
                    if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
                    return false;
                }
            }

            const std::string& s_;
            std::size_t pos_ = 0;
            int depth_ = 0;
    };

    inline bool is_valid_json(const std::string& text)
    {
        return JsonValidator(text).valid();
    }
}

#define TEST_CONCAT_INNER(a, b) a##b
#define TEST_CONCAT(a, b) TEST_CONCAT_INNER(a, b)
#define TEST(name) \
    static void name(); \
    static test::Register TEST_CONCAT(register_, name)(#name, __FILE__, name); \
    static void name()
#define CHECK(expr) test::check_true(static_cast<bool>(expr), #expr, __FILE__, __LINE__)
#define CHECK_EQ(actual, expected) test::check_equal((actual), (expected), #actual " == " #expected, __FILE__, __LINE__)
#define CHECK_CONTAINS(text, needle) test::check_contains((text), (needle), #text " contains " #needle, __FILE__, __LINE__)
#define SKIP(reason) do { test::current_skipped = true; std::cout << "      skipped: " << (reason) << "\n"; return; } while (0)
