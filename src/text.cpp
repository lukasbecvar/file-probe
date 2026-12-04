#include <array>
#include <fstream>
#include <vector>
#include "file_probe/text.hpp"
#include "file_probe/utils.hpp"

namespace file_probe
{
    namespace
    {
        bool starts_with(const unsigned char* data, std::size_t size, std::initializer_list<unsigned char> bytes)
        {
            if (size < bytes.size())
            {
                return false;
            }
            std::size_t index = 0;
            for (unsigned char byte : bytes)
            {
                if (data[index++] != byte)
                {
                    return false;
                }
            }
            return true;
        }

        bool is_allowed_control(unsigned char c)
        {
            return c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r' || c == 0x1B || c == '\b';
        }

        std::optional<std::string> detect_utf16_without_bom(const unsigned char* data, std::size_t size)
        {
            if (size < 8)
            {
                return std::nullopt;
            }
            const std::size_t pairs = size / 2;
            std::size_t even_zero = 0;
            std::size_t odd_zero = 0;
            for (std::size_t i = 0; i < pairs; ++i)
            {
                if (data[i * 2] == 0) ++even_zero;
                if (data[i * 2 + 1] == 0) ++odd_zero;
            }
            if (odd_zero * 10 > pairs * 9 && even_zero * 20 <= pairs) return std::string("UTF-16LE");
            if (even_zero * 10 > pairs * 9 && odd_zero * 20 <= pairs) return std::string("UTF-16BE");
            return std::nullopt;
        }
    }

    TextProbe probe_text(const unsigned char* data, std::size_t size)
    {
        TextProbe result;
        if (size == 0)
        {
            result.is_text = true;
            result.encoding = "Empty";
            return result;
        }
        if (starts_with(data, size, {0xFF, 0xFE, 0x00, 0x00}))
        {
            return {true, "UTF-32LE", true};
        }
        if (starts_with(data, size, {0x00, 0x00, 0xFE, 0xFF}))
        {
            return {true, "UTF-32BE", true};
        }
        if (starts_with(data, size, {0xFF, 0xFE}))
        {
            return {true, "UTF-16LE", true};
        }
        if (starts_with(data, size, {0xFE, 0xFF}))
        {
            return {true, "UTF-16BE", true};
        }

        std::size_t offset = 0;
        if (starts_with(data, size, {0xEF, 0xBB, 0xBF}))
        {
            result.has_bom = true;
            offset = 3;
        }

        std::size_t nul_bytes = 0;
        std::size_t control_bytes = 0;
        std::size_t invalid_utf8 = 0;
        std::size_t multibyte = 0;
        std::size_t index = offset;

        while (index < size)
        {
            const unsigned char c = data[index];
            if (c < 0x80)
            {
                if (c == 0)
                {
                    ++nul_bytes;
                }
                else if ((c < 0x20 && !is_allowed_control(c)) || c == 0x7F)
                {
                    ++control_bytes;
                }
                ++index;
                continue;
            }

            const int length = utf8_sequence_length(data + index, size - index);
            if (length > 0)
            {
                ++multibyte;
                index += static_cast<std::size_t>(length);
            }
            else if (length < 0)
            {
                break;
            }
            else
            {
                ++invalid_utf8;
                ++index;
            }
        }

        const std::size_t sampled = size - offset;
        if (nul_bytes > 0)
        {
            if (auto utf16 = detect_utf16_without_bom(data, size))
            {
                return {true, *utf16, false};
            }
            return result;
        }

        if (control_bytes * 100 > sampled * 2)
        {
            return result;
        }

        if (invalid_utf8 == 0)
        {
            result.is_text = true;
            result.encoding = multibyte > 0 || result.has_bom ? "UTF-8" : "ASCII";
            return result;
        }

        if (invalid_utf8 * 100 < sampled * 30)
        {
            result.is_text = true;
            result.encoding = "8-bit (ISO-8859 / Windows-125x)";
        }
        return result;
    }

    std::optional<TextStats> analyze_text(const std::filesystem::path& path, const TextProbe& probe)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            return std::nullopt;
        }

        TextStats stats;
        stats.encoding = probe.encoding;
        stats.has_bom = probe.has_bom;
        const bool wide = probe.encoding.rfind("UTF-16", 0) == 0 || probe.encoding.rfind("UTF-32", 0) == 0;
        const std::size_t unit = probe.encoding.rfind("UTF-32", 0) == 0 ? 4 : (wide ? 2 : 1);
        const bool big_endian = probe.encoding.size() >= 2 && probe.encoding.compare(probe.encoding.size() - 2, 2, "BE") == 0;
        const bool utf8 = probe.encoding == "UTF-8" || probe.encoding == "ASCII";
        std::uint64_t lf = 0;
        std::uint64_t crlf = 0;
        std::uint64_t cr = 0;
        std::uint64_t current_line = 0;
        bool line_has_content = false;
        bool in_word = false;
        bool previous_cr = false;
        std::uint32_t last_char = 0;
        std::uint32_t before_newline = 0;
        bool skipped_bom = false;
        std::vector<unsigned char> buffer(1 << 16);
        std::array<unsigned char, 4> carry {};
        std::size_t carry_size = 0;

        auto finish_line = [&]()
        {
            ++stats.lines;
            if (current_line > stats.longest_line)
            {
                stats.longest_line = current_line;
            }
            if (!line_has_content)
            {
                ++stats.blank_lines;
            }
            if (before_newline == ' ' || before_newline == '\t')
            {
                stats.has_trailing_whitespace = true;
            }
            current_line = 0;
            line_has_content = false;
            before_newline = 0;
        };

        auto consume = [&](std::uint32_t ch)
        {
            if (!skipped_bom)
            {
                skipped_bom = true;
                if (ch == 0xFEFF)
                {
                    return;
                }
            }
            ++stats.characters;

            if (ch == '\n')
            {
                if (previous_cr)
                {
                    ++crlf;
                    --cr;
                }
                else
                {
                    ++lf;
                    finish_line();
                }
                previous_cr = false;
                in_word = false;
                last_char = ch;
                return;
            }
            if (previous_cr)
            {
                previous_cr = false;
            }
            if (ch == '\r')
            {
                ++cr;
                previous_cr = true;
                finish_line();
                in_word = false;
                last_char = ch;
                return;
            }

            const bool space = ch == ' ' || ch == '\t' || ch == '\v' || ch == '\f' || ch == 0xA0 || ch == 0x3000;
            if (ch == '\t')
            {
                stats.has_tabs = true;
            }
            if (space)
            {
                in_word = false;
            }
            else
            {
                if (!in_word)
                {
                    ++stats.words;
                }
                in_word = true;
                line_has_content = true;
            }
            ++current_line;
            before_newline = ch;
            last_char = ch;
        };

        while (file)
        {
            file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            const auto bytes = static_cast<std::size_t>(file.gcount());
            if (bytes == 0)
            {
                break;
            }

            std::size_t index = 0;
            if (utf8)
            {
                while (carry_size > 0 && carry_size < carry.size() && index < bytes)
                {
                    carry[carry_size++] = buffer[index++];
                    const int length = utf8_sequence_length(carry.data(), carry_size);
                    if (length != -1 || carry_size == 4)
                    {
                        consume(length > 0 ? 0x80 : 0xFFFD);
                        carry_size = 0;
                    }
                }
                while (index < bytes)
                {
                    const unsigned char c = buffer[index];
                    if (c < 0x80)
                    {
                        consume(c);
                        ++index;
                        continue;
                    }
                    const int length = utf8_sequence_length(buffer.data() + index, bytes - index);
                    if (length > 0)
                    {
                        std::uint32_t cp = 0;
                        if (length == 2) cp = ((c & 0x1F) << 6) | (buffer[index + 1] & 0x3F);
                        else if (length == 3) cp = ((c & 0x0F) << 12) | ((buffer[index + 1] & 0x3F) << 6) | (buffer[index + 2] & 0x3F);
                        else cp = 0x10000;
                        consume(cp);
                        index += static_cast<std::size_t>(length);
                    }
                    else if (length < 0)
                    {
                        carry_size = bytes - index;
                        std::copy(buffer.begin() + static_cast<std::ptrdiff_t>(index), buffer.begin() + static_cast<std::ptrdiff_t>(bytes), carry.begin());
                        index = bytes;
                    }
                    else
                    {
                        consume(0xFFFD);
                        ++index;
                    }
                }
            }
            else if (wide)
            {
                std::size_t start = 0;
                while (carry_size > 0 && carry_size < carry.size() && start < bytes)
                {
                    carry[carry_size++] = buffer[start++];
                    if (carry_size == unit) {
                        std::uint32_t value = 0;
                        for (std::size_t b = 0; b < unit; ++b)
                        {
                            const std::size_t shift = big_endian ? (unit - 1 - b) * 8 : b * 8;
                            value |= static_cast<std::uint32_t>(carry[b]) << shift;
                        }
                        if (!(unit == 2 && value >= 0xDC00 && value <= 0xDFFF))
                        {
                            consume(value);
                        }
                        carry_size = 0;
                    }
                }
                for (index = start; index + unit <= bytes; index += unit)
                {
                    std::uint32_t value = 0;
                    for (std::size_t b = 0; b < unit; ++b)
                    {
                        const std::size_t shift = big_endian ? (unit - 1 - b) * 8 : b * 8;
                        value |= static_cast<std::uint32_t>(buffer[index + b]) << shift;
                    }
                    if (unit == 2 && value >= 0xDC00 && value <= 0xDFFF)
                    {
                        continue;
                    }
                    consume(value);
                }
                carry_size = bytes - index;
                std::copy(buffer.begin() + static_cast<std::ptrdiff_t>(index), buffer.begin() + static_cast<std::ptrdiff_t>(bytes), carry.begin());
            }
            else
            {
                for (; index < bytes; ++index)
                {
                    consume(buffer[index] < 0x80 ? buffer[index] : 0xE9);
                }
            }
        }

        if (file.bad())
        {
            return std::nullopt;
        }

        if (current_line > 0 || line_has_content)
        {
            finish_line();
        }
        stats.trailing_newline = last_char == '\n' || last_char == '\r';

        const int kinds = (lf > 0) + (crlf > 0) + (cr > 0);
        if (kinds == 0)
        {
            stats.line_endings = "None";
        }
        else if (kinds > 1) {
            stats.line_endings = "Mixed (LF: " + std::to_string(lf) + ", CRLF: " + std::to_string(crlf) + ", CR: " + std::to_string(cr) + ")";
        }
        else if (crlf > 0)
        {
            stats.line_endings = "CRLF (Windows)";
        }
        else if (cr > 0)
        {
            stats.line_endings = "CR (classic Mac)";
        }
        else
        {
            stats.line_endings = "LF (Unix)";
        }
        return stats;
    }
}
