#pragma once
#include <cstdint>
#include <ctime>
#include <optional>
#include <string>
#include <vector>
#include <sys/types.h>

namespace file_probe
{
    std::string to_lowercase(std::string value);
    std::string trim(const std::string& value);
    std::string join(const std::vector<std::string>& values, const std::string& separator);
    std::string plural(std::uint64_t count, const std::string& singular, const std::string& plural_form = "");
    std::string format_size(std::uint64_t size);
    std::string format_size_detailed(std::uint64_t size);
    std::string format_thousands(std::uint64_t value);
    std::string format_fixed(double value, int precision);
    std::string format_bitrate(std::int64_t bits_per_second);
    std::string format_permissions(mode_t mode);
    std::string format_mode_octal(mode_t mode);
    std::string format_time(std::time_t seconds);
    std::string format_time_iso(std::time_t seconds, long nanoseconds);
    std::string format_relative_time(std::time_t value, std::time_t now);
    std::string format_duration_clock(double seconds);
    std::string format_duration_words(double seconds);
    int utf8_sequence_length(const unsigned char* data, std::size_t available);
    bool is_valid_utf8(const std::string& value);
    std::string json_escape(const std::string& input);
    std::string json_string(const std::string& input);
    std::optional<std::vector<unsigned char>> read_file_bytes(const std::string& path, std::size_t max_bytes, std::uint64_t offset = 0);
    bool stderr_is_terminal();

    class ProgressLine
    {
        public:
            explicit ProgressLine(bool enabled);
            ~ProgressLine();
            void update(const std::string& text);
            void clear();

        private:
            bool enabled_;
            bool visible_ = false;
            std::int64_t last_update_ms_ = 0;
    };
}
