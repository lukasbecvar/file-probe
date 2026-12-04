#include <regex>
#include "framework.hpp"
#include "file_probe/utils.hpp"

using namespace file_probe;

TEST(json_escape_keeps_utf8) {
    CHECK_EQ(json_escape("Lukáš Bečvář"), "Lukáš Bečvář");
    CHECK_EQ(json_escape("a\"b\\c\n\t"), "a\\\"b\\\\c\\n\\t");
    CHECK_EQ(json_escape(std::string("\x01", 1)), "\\u0001");
    CHECK_EQ(json_escape(std::string("\0", 1)), "\\u0000");
    CHECK_EQ(json_escape("\x7f"), "\\u007F");
    CHECK_EQ(json_escape("bad\xff"), "bad\\uFFFD");
    CHECK_EQ(json_escape("\xC3"), "\\uFFFD");  // truncated sequence at the end
    CHECK_EQ(json_escape("emoji 😀"), "emoji 😀");
    CHECK_EQ(json_string("x"), "\"x\"");
    CHECK(test::is_valid_json(json_string(std::string("\x01\x02\xff\xfe\"\\/\b\f\r", 11))));
}

TEST(utf8_validation) {
    auto len = [](const std::string& s) {
        return utf8_sequence_length(reinterpret_cast<const unsigned char*>(s.data()), s.size());
    };
    CHECK_EQ(len("a"), 1);
    CHECK_EQ(len("é"), 2);
    CHECK_EQ(len("€"), 3);
    CHECK_EQ(len("😀"), 4);
    CHECK_EQ(len("\x80"), 0);              // lone continuation byte
    CHECK_EQ(len("\xC0\xAF"), 0);          // overlong encoding of '/'
    CHECK_EQ(len("\xE0\x80\xAF"), 0);      // overlong 3-byte
    CHECK_EQ(len("\xED\xA0\x80"), 0);      // UTF-16 surrogate
    CHECK_EQ(len("\xF4\x90\x80\x80"), 0);  // beyond U+10FFFF
    CHECK_EQ(len("\xF8\x88\x80\x80"), 0);  // 5-byte form
    CHECK_EQ(len("\xE2\x82"), -1);         // valid so far, truncated
    CHECK_EQ(len("\xC3("), 0);
    CHECK(is_valid_utf8("Příliš žluťoučký kůň"));
    CHECK(is_valid_utf8(""));
    CHECK(!is_valid_utf8("caf\xe9"));
}

TEST(string_helpers) {
    CHECK_EQ(to_lowercase("AbC.PNG"), "abc.png");
    CHECK_EQ(trim("  \t hello \n"), "hello");
    CHECK_EQ(trim(std::string("x\0\0", 3)), "x");
    CHECK_EQ(trim("   "), "");
    CHECK_EQ(join({"a", "b", "c"}, ", "), "a, b, c");
    CHECK_EQ(join({}, ", "), "");
    CHECK_EQ(plural(1, "file"), "1 file");
    CHECK_EQ(plural(0, "file"), "0 files");
    CHECK_EQ(plural(2, "entry", "entries"), "2 entries");
}

TEST(size_formatting) {
    CHECK_EQ(format_size(0), "0 B");
    CHECK_EQ(format_size(1023), "1023 B");
    CHECK_EQ(format_size(1024), "1.00 KiB");
    CHECK_EQ(format_size(1536), "1.50 KiB");
    CHECK_EQ(format_size(5ULL << 30), "5.00 GiB");
    CHECK_EQ(format_size(UINT64_MAX), "16.00 EiB");
    CHECK_EQ(format_thousands(0), "0");
    CHECK_EQ(format_thousands(999), "999");
    CHECK_EQ(format_thousands(1000), "1,000");
    CHECK_EQ(format_thousands(1234567), "1,234,567");
    CHECK_EQ(format_size_detailed(1), "1 byte");
    CHECK_EQ(format_size_detailed(1023), "1023 bytes");
    CHECK_EQ(format_size_detailed(2048), "2.00 KiB (2,048 bytes)");
}

TEST(number_formatting) {
    CHECK_EQ(format_fixed(3.14159, 2), "3.14");
    CHECK_EQ(format_fixed(2.0, 0), "2");
    CHECK_EQ(format_bitrate(999), "999 b/s");
    CHECK_EQ(format_bitrate(1500), "1.50 kb/s");
    CHECK_EQ(format_bitrate(128000), "128 kb/s");
    CHECK_EQ(format_bitrate(45600000), "45.6 Mb/s");
}

TEST(permission_formatting) {
    CHECK_EQ(format_permissions(0755), "rwxr-xr-x");
    CHECK_EQ(format_permissions(0000), "---------");
    CHECK_EQ(format_permissions(0777), "rwxrwxrwx");
    CHECK_EQ(format_permissions(04755), "rwsr-xr-x");
    CHECK_EQ(format_permissions(04644), "rwSr--r--");
    CHECK_EQ(format_permissions(02755), "rwxr-sr-x");
    CHECK_EQ(format_permissions(02644), "rw-r-Sr--");
    CHECK_EQ(format_permissions(01777), "rwxrwxrwt");
    CHECK_EQ(format_permissions(01776), "rwxrwxrwT");
    CHECK_EQ(format_mode_octal(04755), "4755");
    CHECK_EQ(format_mode_octal(0644), "0644");
    CHECK_EQ(format_mode_octal(0100644), "0644");  // file type bits are ignored
}

TEST(duration_and_relative_time) {
    CHECK_EQ(format_duration_words(0.5), "0.50 seconds");
    CHECK_EQ(format_duration_words(1), "1 second");
    CHECK_EQ(format_duration_words(61), "1 minute 1 second");
    CHECK_EQ(format_duration_words(3661), "1 hour 1 minute 1 second");
    CHECK_EQ(format_duration_words(7200), "2 hours");
    CHECK_EQ(format_duration_words(-5), "0.00 seconds");
    CHECK_EQ(format_duration_clock(0), "0:00:00.000");
    CHECK_EQ(format_duration_clock(3723.5), "1:02:03.500");
    CHECK_EQ(format_duration_clock(36000), "10:00:00.000");
    CHECK_EQ(format_relative_time(1000, 1000), "just now");
    CHECK_EQ(format_relative_time(1000 - 5, 1000), "just now");
    CHECK_EQ(format_relative_time(1000 - 90, 1000), "1 minute ago");
    CHECK_EQ(format_relative_time(1000 - 3 * 86400, 1000), "3 days ago");
    CHECK_EQ(format_relative_time(1000 - 14 * 86400, 1000), "2 weeks ago");
    CHECK_EQ(format_relative_time(1000 - 400 * 86400, 1000), "1 year ago");
    CHECK_EQ(format_relative_time(1000 + 7200, 1000), "in 2 hours");
}

TEST(time_formatting) {
    const std::regex iso(R"(^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(\.\d{9})?[+-]\d{2}:\d{2}$)");
    CHECK(std::regex_match(format_time_iso(1700000000, 0), iso));
    CHECK(std::regex_match(format_time_iso(1700000000, 123456789), iso));
    CHECK_CONTAINS(format_time_iso(1700000000, 5), ".000000005");
    const std::regex human(R"(^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2} [+-]\d{4}$)");
    CHECK(std::regex_match(format_time(1700000000), human));
}

TEST(read_file_bytes_with_offset) {
    const auto path = test::write_file("bytes.txt", "0123456789");
    const auto head = read_file_bytes(path.string(), 4);
    CHECK(head.has_value());
    CHECK_EQ(std::string(head->begin(), head->end()), "0123");
    const auto tail = read_file_bytes(path.string(), 100, 7);
    CHECK(tail.has_value());
    CHECK_EQ(std::string(tail->begin(), tail->end()), "789");
    CHECK(read_file_bytes(path.string(), 10, 50)->empty());
    CHECK(!read_file_bytes((test::temp_dir() / "missing").string(), 10));
}
