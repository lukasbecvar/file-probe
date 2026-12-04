#include <cmath>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unistd.h>
#include <algorithm>
#include <sys/stat.h>
#include "file_probe/utils.hpp"

namespace file_probe
{
    std::string to_lowercase(std::string value)
    {
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return value;
    }

    std::string trim(const std::string& value)
    {
        const auto is_space = [](unsigned char c) { return std::isspace(c) != 0 || c == '\0'; };
        std::size_t begin = 0;
        std::size_t end = value.size();
        while (begin < end && is_space(static_cast<unsigned char>(value[begin])))
        {
            ++begin;
        }
        while (end > begin && is_space(static_cast<unsigned char>(value[end - 1])))
        {
            --end;
        }
        return value.substr(begin, end - begin);
    }

    std::string join(const std::vector<std::string>& values, const std::string& separator)
    {
        std::string result;
        for (std::size_t i = 0; i < values.size(); ++i)
        {
            if (i > 0)
            {
                result += separator;
            }
            result += values[i];
        }
        return result;
    }

    std::string plural(std::uint64_t count, const std::string& singular, const std::string& plural_form)
    {
        if (count == 1)
        {
            return "1 " + singular;
        }
        return std::to_string(count) + " " + (plural_form.empty() ? singular + "s" : plural_form);
    }

    std::string format_size(std::uint64_t size)
    {
        static const char* kUnits[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
        constexpr std::size_t kUnitCount = sizeof(kUnits) / sizeof(kUnits[0]);
        std::size_t unit_index = 0;
        double value = static_cast<double>(size);
        while (value >= 1024.0 && unit_index < kUnitCount - 1)
        {
            value /= 1024.0;
            ++unit_index;
        }

        std::ostringstream oss;
        oss << std::fixed << std::setprecision(unit_index == 0 ? 0 : 2) << value << ' ' << kUnits[unit_index];
        return oss.str();
    }

    std::string format_thousands(std::uint64_t value)
    {
        std::string digits = std::to_string(value);
        std::string result;
        const std::size_t length = digits.size();
        for (std::size_t i = 0; i < length; ++i)
        {
            if (i > 0 && (length - i) % 3 == 0)
            {
                result += ',';
            }
            result += digits[i];
        }
        return result;
    }

    std::string format_size_detailed(std::uint64_t size)
    {
        if (size < 1024)
        {
            return plural(size, "byte");
        }
        return format_size(size) + " (" + format_thousands(size) + " bytes)";
    }

    std::string format_fixed(double value, int precision)
    {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(precision) << value;
        return oss.str();
    }

    std::string format_bitrate(std::int64_t bits_per_second)
    {
        double rate = static_cast<double>(bits_per_second);
        static const char* kUnits[] = {"b/s", "kb/s", "Mb/s", "Gb/s"};
        int unit_index = 0;
        while (rate >= 1000.0 && unit_index < 3)
        {
            rate /= 1000.0;
            ++unit_index;
        }
        const int precision = unit_index == 0 ? 0 : (rate < 10.0 ? 2 : (rate < 100.0 ? 1 : 0));
        return format_fixed(rate, precision) + " " + kUnits[unit_index];
    }

    std::string format_permissions(mode_t mode)
    {
        std::string symbols = "---------";
        if (mode & S_IRUSR) symbols[0] = 'r';
        if (mode & S_IWUSR) symbols[1] = 'w';
        if (mode & S_IXUSR) symbols[2] = 'x';
        if (mode & S_IRGRP) symbols[3] = 'r';
        if (mode & S_IWGRP) symbols[4] = 'w';
        if (mode & S_IXGRP) symbols[5] = 'x';
        if (mode & S_IROTH) symbols[6] = 'r';
        if (mode & S_IWOTH) symbols[7] = 'w';
        if (mode & S_IXOTH) symbols[8] = 'x';
        if (mode & S_ISUID) symbols[2] = (mode & S_IXUSR) ? 's' : 'S';
        if (mode & S_ISGID) symbols[5] = (mode & S_IXGRP) ? 's' : 'S';
        if (mode & S_ISVTX) symbols[8] = (mode & S_IXOTH) ? 't' : 'T';
        return symbols;
    }

    std::string format_mode_octal(mode_t mode)
    {
        std::ostringstream oss;
        oss << std::oct << std::setw(4) << std::setfill('0') << (mode & 07777);
        return oss.str();
    }

    namespace
    {
        std::tm local_tm(std::time_t seconds)
        {
            std::tm snapshot {};
            localtime_r(&seconds, &snapshot);
            return snapshot;
        }
    }

    std::string format_time(std::time_t seconds)
    {
        std::tm snapshot = local_tm(seconds);
        std::ostringstream oss;
        oss << std::put_time(&snapshot, "%Y-%m-%d %H:%M:%S %z");
        return oss.str();
    }

    std::string format_time_iso(std::time_t seconds, long nanoseconds)
    {
        std::tm snapshot = local_tm(seconds);
        char zone[8] = {0};
        std::strftime(zone, sizeof(zone), "%z", &snapshot);
        std::string zone_text = zone;
        if (zone_text.size() == 5)
        {
            zone_text.insert(3, ":");
        }

        std::ostringstream oss;
        oss << std::put_time(&snapshot, "%Y-%m-%dT%H:%M:%S");
        if (nanoseconds > 0)
        {
            oss << '.' << std::setw(9) << std::setfill('0') << nanoseconds;
        }
        oss << zone_text;
        return oss.str();
    }

    std::string format_relative_time(std::time_t value, std::time_t now)
    {
        const double diff = std::difftime(now, value);
        const bool future = diff < 0;
        const std::uint64_t seconds = static_cast<std::uint64_t>(std::fabs(diff));

        if (seconds < 10)
        {
            return "just now";
        }

        struct Unit
        {
            std::uint64_t length;
            const char* name;
        };
        static const Unit kUnits[] =
        {
            {365ULL * 24 * 3600, "year"},
            {30ULL * 24 * 3600, "month"},
            {7ULL * 24 * 3600, "week"},
            {24ULL * 3600, "day"},
            {3600ULL, "hour"},
            {60ULL, "minute"},
            {1ULL, "second"}
        };

        for (const auto& unit : kUnits)
        {
            if (seconds >= unit.length)
            {
                const std::string amount = plural(seconds / unit.length, unit.name);
                return future ? "in " + amount : amount + " ago";
            }
        }
        return "just now";
    }

    std::string format_duration_clock(double seconds)
    {
        if (!(seconds >= 0.0))
        {
            seconds = 0.0;
        }
        const auto total_ms = static_cast<std::uint64_t>(std::llround(seconds * 1000.0));
        const std::uint64_t hours = total_ms / 3600000;
        const std::uint64_t minutes = (total_ms / 60000) % 60;
        const std::uint64_t secs = (total_ms / 1000) % 60;
        const std::uint64_t millis = total_ms % 1000;

        std::ostringstream oss;
        oss << hours << ':' << std::setw(2) << std::setfill('0') << minutes << ':' << std::setw(2) << secs << '.' << std::setw(3) << millis;
        return oss.str();
    }

    std::string format_duration_words(double seconds)
    {
        if (!(seconds >= 0.0))
        {
            seconds = 0.0;
        }
        if (seconds < 1.0)
        {
            return format_fixed(seconds, 2) + " seconds";
        }

        const auto total = static_cast<std::uint64_t>(std::llround(seconds));
        const std::uint64_t hours = total / 3600;
        const std::uint64_t minutes = (total % 3600) / 60;
        const std::uint64_t secs = total % 60;

        std::vector<std::string> parts;
        if (hours > 0)
        {
            parts.push_back(plural(hours, "hour"));
        }
        if (minutes > 0)
        {
            parts.push_back(plural(minutes, "minute"));
        }
        if (secs > 0 || parts.empty())
        {
            parts.push_back(plural(secs, "second"));
        }
        return join(parts, " ");
    }

    int utf8_sequence_length(const unsigned char* data, std::size_t available)
    {
        if (available == 0)
        {
            return 0;
        }
        const unsigned char lead = data[0];
        int length = 0;
        std::uint32_t min_codepoint = 0;
        std::uint32_t codepoint = 0;

        if (lead < 0x80)
        {
            return 1;
        }
        else if ((lead & 0xE0) == 0xC0)
        {
            length = 2;
            min_codepoint = 0x80;
            codepoint = lead & 0x1F;
        }
        else if ((lead & 0xF0) == 0xE0)
        {
            length = 3;
            min_codepoint = 0x800;
            codepoint = lead & 0x0F;
        }
        else if ((lead & 0xF8) == 0xF0)
        {
            length = 4;
            min_codepoint = 0x10000;
            codepoint = lead & 0x07;
        }
        else
        {
            return 0;
        }

        for (int i = 1; i < length; ++i)
        {
            if (static_cast<std::size_t>(i) >= available)
            {
                return -1;
            }
            if ((data[i] & 0xC0) != 0x80)
            {
                return 0;
            }
            codepoint = (codepoint << 6) | (data[i] & 0x3F);
        }

        if (codepoint < min_codepoint || codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF))
        {
            return 0;
        }
        return length;
    }

    bool is_valid_utf8(const std::string& value)
    {
        const auto* data = reinterpret_cast<const unsigned char*>(value.data());
        std::size_t index = 0;
        while (index < value.size())
        {
            const int length = utf8_sequence_length(data + index, value.size() - index);
            if (length <= 0)
            {
                return false;
            }
            index += static_cast<std::size_t>(length);
        }
        return true;
    }

    std::string json_escape(const std::string& input)
    {
        std::string out;
        out.reserve(input.size() + 8);
        const auto* data = reinterpret_cast<const unsigned char*>(input.data());
        std::size_t index = 0;

        while (index < input.size())
        {
            const unsigned char c = data[index];
            switch (c)
            {
                case '"': out += "\\\""; ++index; continue;
                case '\\': out += "\\\\"; ++index; continue;
                case '\b': out += "\\b"; ++index; continue;
                case '\f': out += "\\f"; ++index; continue;
                case '\n': out += "\\n"; ++index; continue;
                case '\r': out += "\\r"; ++index; continue;
                case '\t': out += "\\t"; ++index; continue;
                default: break;
            }

            if (c < 0x20 || c == 0x7F)
            {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04X", c);
                out += buffer;
                ++index;
                continue;
            }

            if (c < 0x80)
            {
                out += static_cast<char>(c);
                ++index;
                continue;
            }

            const int length = utf8_sequence_length(data + index, input.size() - index);
            if (length > 0)
            {
                out.append(input, index, static_cast<std::size_t>(length));
                index += static_cast<std::size_t>(length);
            }
            else
            {
                out += "\\uFFFD";
                ++index;
            }
        }
        return out;
    }

    std::string json_string(const std::string& input)
    {
        return "\"" + json_escape(input) + "\"";
    }

    std::optional<std::vector<unsigned char>> read_file_bytes(const std::string& path, std::size_t max_bytes, std::uint64_t offset)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            return std::nullopt;
        }
        if (offset > 0)
        {
            file.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
            if (!file)
            {
                return std::vector<unsigned char> {};
            }
        }

        std::vector<unsigned char> buffer(max_bytes);
        file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(max_bytes));
        buffer.resize(static_cast<std::size_t>(file.gcount()));
        if (file.bad())
        {
            return std::nullopt;
        }
        return buffer;
    }

    bool stderr_is_terminal()
    {
        return isatty(STDERR_FILENO) == 1;
    }

    namespace
    {
        std::int64_t monotonic_ms()
        {
            using namespace std::chrono;
            return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
        }
    }

    ProgressLine::ProgressLine(bool enabled) : enabled_(enabled && stderr_is_terminal())
    {
        last_update_ms_ = monotonic_ms();
    }

    ProgressLine::~ProgressLine()
    {
        clear();
    }

    void ProgressLine::update(const std::string& text)
    {
        if (!enabled_)
        {
            return;
        }
        const std::int64_t now = monotonic_ms();
        if (now - last_update_ms_ < (visible_ ? 120 : 400))
        {
            return;
        }
        last_update_ms_ = now;
        std::fprintf(stderr, "\r\033[2K%s", text.c_str());
        std::fflush(stderr);
        visible_ = true;
    }

    void ProgressLine::clear()
    {
        if (enabled_ && visible_)
        {
            std::fprintf(stderr, "\r\033[2K");
            std::fflush(stderr);
            visible_ = false;
        }
    }
}
