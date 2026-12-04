#include "framework.hpp"
#include "file_probe/text.hpp"

using namespace file_probe;

namespace {
    TextProbe probe(const std::string& s) {
        return probe_text(reinterpret_cast<const unsigned char*>(s.data()), s.size());
    }

    std::optional<TextStats> stats_for(const std::string& name, const std::string& content) {
        const auto path = test::write_file(name, content);
        return analyze_text(path, probe(content.substr(0, 16384)));
    }
}

TEST(text_probe_encodings) {
    CHECK(probe("hello world\n").is_text);
    CHECK_EQ(probe("hello world\n").encoding, "ASCII");
    CHECK_EQ(probe("").encoding, "Empty");
    const std::string czech = "Příliš žluťoučký kůň úpěl ďábelské ódy. ";
    std::string lots;
    for (int i = 0; i < 20; ++i) lots += czech;  // heavy diacritics used to be classified as binary
    CHECK(probe(lots).is_text);
    CHECK_EQ(probe(lots).encoding, "UTF-8");
    CHECK(!probe(std::string("\x7F" "ELF\x02\x01\x01\0\0\0", 10)).is_text);
    CHECK(probe("\xEF\xBB\xBFhello").has_bom);
    CHECK_EQ(probe("\xEF\xBB\xBFhello").encoding, "UTF-8");
    CHECK_EQ(probe(std::string("\xFF\xFEh\0i\0", 6)).encoding, "UTF-16LE");
    CHECK_EQ(probe(std::string("\xFE\xFF\0h\0i", 6)).encoding, "UTF-16BE");
    CHECK_EQ(probe(std::string("\xFF\xFE\0\0h\0\0\0", 8)).encoding, "UTF-32LE");
    CHECK_EQ(probe(std::string("h\0e\0l\0l\0o\0 \0w\0o\0r\0l\0d\0", 22)).encoding, "UTF-16LE");
    CHECK_EQ(probe(std::string("\0h\0e\0l\0l\0o\0 \0w\0o\0r\0l\0d", 22)).encoding, "UTF-16BE");
    CHECK(probe("caf\xe9 au lait, cr\xe8me br\xfbl\xe9" "e").is_text);  // Latin-1
    CHECK_EQ(probe("caf\xe9 au lait").encoding.rfind("8-bit", 0), 0u);
    CHECK(probe("\033[31mred log line\033[0m\n").is_text);  // ANSI colours are fine
}

TEST(text_probe_rejects_binary) {
    std::string random_bytes;
    unsigned state = 12345;
    for (int i = 0; i < 4096; ++i) {
        state = state * 1103515245u + 12345u;
        random_bytes += static_cast<char>((state >> 16) & 0xFF);
    }
    CHECK(!probe(random_bytes).is_text);
    std::string controls(200, 'a');
    for (int i = 0; i < 20; ++i) controls[static_cast<std::size_t>(i) * 10] = '\x02';
    CHECK(!probe(controls).is_text);
}

TEST(text_statistics) {
    const auto stats = analyze_text(test::write_file("stats.txt", "one two\r\nthree\r\n\r\nčtyři  pět\r\n"), TextProbe {true, "UTF-8", false});
    CHECK(stats.has_value());
    CHECK_EQ(stats->lines, 4u);
    CHECK_EQ(stats->blank_lines, 1u);
    CHECK_EQ(stats->words, 5u);
    CHECK_EQ(stats->line_endings, "CRLF (Windows)");
    CHECK(stats->trailing_newline);
    CHECK_EQ(stats->longest_line, 10u);

    const auto mixed = analyze_text(test::write_file("mixed.txt", "a\nb\r\nc"), TextProbe {true, "ASCII", false});
    CHECK_EQ(mixed->lines, 3u);
    CHECK(!mixed->trailing_newline);
    CHECK(mixed->line_endings.rfind("Mixed", 0) == 0);
}

TEST(text_line_ending_kinds) {
    CHECK_EQ(stats_for("lf.txt", "a\nb\n")->line_endings, "LF (Unix)");
    CHECK_EQ(stats_for("cr.txt", "a\rb\r")->line_endings, "CR (classic Mac)");
    CHECK_EQ(stats_for("cr.txt", "a\rb\r")->lines, 2u);
    CHECK_EQ(stats_for("none.txt", "single line")->line_endings, "None");
    CHECK_EQ(stats_for("none.txt", "single line")->lines, 1u);
}

TEST(text_whitespace_flags) {
    const auto tabs = stats_for("tabs.txt", "a\tb\nclean\n");
    CHECK(tabs->has_tabs);
    CHECK(!tabs->has_trailing_whitespace);
    const auto trailing = stats_for("trailing.txt", "ok\nspace \nok\n");
    CHECK(trailing->has_trailing_whitespace);
    // A blank line after a line ending in a space must not be confused.
    const auto blank = stats_for("blank.txt", "ok\n\nok\n");
    CHECK(!blank->has_trailing_whitespace);
    CHECK_EQ(blank->blank_lines, 1u);
}

TEST(text_multibyte_across_read_buffer) {
    // The reader uses 64 KiB chunks; put a 2-byte character exactly on the boundary.
    std::string content(65535, 'a');
    content += "é\n";
    const auto stats = stats_for("boundary.txt", content);
    CHECK_EQ(stats->characters, 65537u);
    CHECK_EQ(stats->lines, 1u);
    CHECK_EQ(stats->longest_line, 65536u);
    CHECK_EQ(stats->words, 1u);
}

TEST(text_utf16_file) {
    std::string content = "\xFF\xFE";
    for (char c : std::string("ab cd\nef\n")) {
        content += c;
        content += '\0';
    }
    const auto stats = stats_for("utf16.txt", content);
    CHECK(stats.has_value());
    CHECK_EQ(stats->encoding, "UTF-16LE");
    CHECK(stats->has_bom);
    CHECK_EQ(stats->lines, 2u);
    CHECK_EQ(stats->words, 3u);
    CHECK_EQ(stats->characters, 9u);  // BOM is not counted
}

TEST(text_latin1_file) {
    const auto stats = stats_for("latin1.txt", "caf\xe9 cr\xe8me\n");
    CHECK(stats.has_value());
    CHECK_EQ(stats->words, 2u);
    CHECK_EQ(stats->characters, 11u);
}

TEST(text_missing_file) {
    CHECK(!analyze_text(test::temp_dir() / "nope.txt", TextProbe {true, "ASCII", false}));
}
