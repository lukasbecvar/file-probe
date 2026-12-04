// Minimal self-contained test runner (no external dependencies).
#include <csignal>
#include <cstring>
#include <fstream>
#include <iostream>
#include <functional>
#include <unistd.h>
#include <sys/stat.h>
#include "file_probe/cli.hpp"
#include "file_probe/hash.hpp"
#include "file_probe/text.hpp"
#include "file_probe/image.hpp"
#include "file_probe/magic.hpp"
#include "file_probe/utils.hpp"
#include "file_probe/render.hpp"
#include "file_probe/collector.hpp"

namespace {
    int g_failures = 0;
    int g_checks = 0;
    std::vector<std::pair<std::string, std::function<void()>>>& registry() {
        static std::vector<std::pair<std::string, std::function<void()>>> tests;
        return tests;
    }

    struct Register {
        Register(const char* name, std::function<void()> fn) { registry().emplace_back(name, std::move(fn)); }
    };

    template <typename A, typename B>
    void check_equal(const A& actual, const B& expected, const char* expr, const char* file, int line) {
        ++g_checks;
        if (!(actual == expected)) {
            ++g_failures;
            std::cerr << "  FAIL " << file << ":" << line << ": " << expr << "\n    actual:   " << actual
                      << "\n    expected: " << expected << "\n";
        }
    }

    void check_true(bool value, const char* expr, const char* file, int line) {
        ++g_checks;
        if (!value) {
            ++g_failures;
            std::cerr << "  FAIL " << file << ":" << line << ": " << expr << "\n";
        }
    }

    std::filesystem::path temp_dir() {
        static const std::filesystem::path dir = [] {
            auto path = std::filesystem::temp_directory_path() / ("file-probe-tests-" + std::to_string(getpid()));
            std::filesystem::create_directories(path);
            return path;
        }();
        return dir;
    }

    std::filesystem::path write_file(const std::string& name, const std::string& content) {
        const auto path = temp_dir() / name;
        std::ofstream(path, std::ios::binary) << content;
        return path;
    }

    const file_probe::Field* find_field(const file_probe::Report& report, const std::string& section, const std::string& key) {
        const auto* found = report.find_section(section);
        return found ? found->find(key) : nullptr;
    }
}

#define TEST(name) \
    static void name(); \
    static Register register_##name(#name, name); \
    static void name()
#define CHECK(expr) check_true((expr), #expr, __FILE__, __LINE__)
#define CHECK_EQ(actual, expected) check_equal((actual), (expected), #actual " == " #expected, __FILE__, __LINE__)

using namespace file_probe;

// ------------------------------------------------------------------ hashes

TEST(md5_known_vectors) {
    CHECK_EQ(hash_hex(HashAlgorithm::Md5, "", 0), "d41d8cd98f00b204e9800998ecf8427e");
    CHECK_EQ(hash_hex(HashAlgorithm::Md5, "abc", 3), "900150983cd24fb0d6963f7d28e17f72");
    const std::string fox = "The quick brown fox jumps over the lazy dog";
    CHECK_EQ(hash_hex(HashAlgorithm::Md5, fox.data(), fox.size()), "9e107d9d372bb6826bd81d3542a419d6");
}

TEST(sha1_known_vectors) {
    CHECK_EQ(hash_hex(HashAlgorithm::Sha1, "", 0), "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    CHECK_EQ(hash_hex(HashAlgorithm::Sha1, "abc", 3), "a9993e364706816aba3e25717850c26c9cd0d89d");
}

TEST(sha256_known_vectors) {
    CHECK_EQ(hash_hex(HashAlgorithm::Sha256, "", 0), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK_EQ(hash_hex(HashAlgorithm::Sha256, "abc", 3), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const std::string two_blocks = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK_EQ(hash_hex(HashAlgorithm::Sha256, two_blocks.data(), two_blocks.size()),
             "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

TEST(file_hashes_match_memory_hashes) {
    std::string data(3 * 1024 * 1024 + 17, '\0');
    for (std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<char>(i * 31 + 7);
    const auto path = write_file("hash.bin", data);
    HashSelection all {true, true, true};
    const auto result = compute_hashes(path, all);
    CHECK(result.has_value());
    CHECK_EQ(*result->md5, hash_hex(HashAlgorithm::Md5, data.data(), data.size()));
    CHECK_EQ(*result->sha1, hash_hex(HashAlgorithm::Sha1, data.data(), data.size()));
    CHECK_EQ(*result->sha256, hash_hex(HashAlgorithm::Sha256, data.data(), data.size()));
}

TEST(digest_length_selects_algorithm) {
    CHECK(algorithm_for_digest(std::string(32, 'a')) == HashAlgorithm::Md5);
    CHECK(algorithm_for_digest(std::string(40, 'B')) == HashAlgorithm::Sha1);
    CHECK(algorithm_for_digest(std::string(64, '0')) == HashAlgorithm::Sha256);
    CHECK(!algorithm_for_digest(std::string(64, 'z')));
    CHECK(!algorithm_for_digest("abc"));
}

// ------------------------------------------------------------------ utils

TEST(json_escape_keeps_utf8) {
    CHECK_EQ(json_escape("Lukáš Bečvář"), "Lukáš Bečvář");
    CHECK_EQ(json_escape("a\"b\\c\n\t"), "a\\\"b\\\\c\\n\\t");
    CHECK_EQ(json_escape(std::string("\x01", 1)), "\\u0001");
    CHECK_EQ(json_escape("bad\xff"), "bad\\uFFFD");
    CHECK_EQ(json_escape("emoji 😀"), "emoji 😀");
}

TEST(size_formatting) {
    CHECK_EQ(format_size(0), "0 B");
    CHECK_EQ(format_size(1023), "1023 B");
    CHECK_EQ(format_size(1536), "1.50 KiB");
    CHECK_EQ(format_size(5ULL << 30), "5.00 GiB");
    CHECK_EQ(format_thousands(1234567), "1,234,567");
    CHECK_EQ(format_size_detailed(1), "1 byte");
    CHECK_EQ(format_size_detailed(2048), "2.00 KiB (2,048 bytes)");
}

TEST(permission_formatting) {
    CHECK_EQ(format_permissions(0755), "rwxr-xr-x");
    CHECK_EQ(format_permissions(04755), "rwsr-xr-x");
    CHECK_EQ(format_permissions(02644), "rw-r-Sr--");
    CHECK_EQ(format_permissions(01777), "rwxrwxrwt");
    CHECK_EQ(format_mode_octal(04755), "4755");
    CHECK_EQ(format_mode_octal(0644), "0644");
}

TEST(duration_and_relative_time) {
    CHECK_EQ(format_duration_words(1), "1 second");
    CHECK_EQ(format_duration_words(3661), "1 hour 1 minute 1 second");
    CHECK_EQ(format_duration_words(7200), "2 hours");
    CHECK_EQ(format_duration_clock(3723.5), "1:02:03.500");
    CHECK_EQ(format_relative_time(1000, 1000), "just now");
    CHECK_EQ(format_relative_time(1000 - 3 * 86400, 1000), "3 days ago");
    CHECK_EQ(format_relative_time(1000 + 7200, 1000), "in 2 hours");
}

// ------------------------------------------------------------------ text

TEST(text_probe_encodings) {
    auto probe = [](const std::string& s) {
        return probe_text(reinterpret_cast<const unsigned char*>(s.data()), s.size());
    };
    CHECK(probe("hello world\n").is_text);
    CHECK_EQ(probe("hello world\n").encoding, "ASCII");
    const std::string czech = "Příliš žluťoučký kůň úpěl ďábelské ódy. ";
    std::string lots;
    for (int i = 0; i < 20; ++i) lots += czech;  // heavy diacritics used to be classified as binary
    CHECK(probe(lots).is_text);
    CHECK_EQ(probe(lots).encoding, "UTF-8");
    CHECK(!probe(std::string("\x7F" "ELF\x02\x01\x01\0\0\0", 10)).is_text);
    CHECK_EQ(probe(std::string("\xFF\xFEh\0i\0", 6)).encoding, "UTF-16LE");
    CHECK_EQ(probe(std::string("h\0e\0l\0l\0o\0 \0w\0o\0r\0l\0d\0", 22)).encoding, "UTF-16LE");
    CHECK(probe("caf\xe9 au lait, cr\xe8me br\xfbl\xe9" "e").is_text);  // Latin-1
}

TEST(text_statistics) {
    const auto path = write_file("stats.txt", "one two\r\nthree\r\n\r\nčtyři  pět\r\n");
    const auto probe = probe_text(reinterpret_cast<const unsigned char*>("x"), 1);
    auto stats = analyze_text(path, TextProbe {true, "UTF-8", false});
    (void)probe;
    CHECK(stats.has_value());
    CHECK_EQ(stats->lines, 4u);
    CHECK_EQ(stats->blank_lines, 1u);
    CHECK_EQ(stats->words, 5u);
    CHECK_EQ(stats->line_endings, "CRLF (Windows)");
    CHECK(stats->trailing_newline);
    CHECK_EQ(stats->longest_line, 10u);

    const auto mixed = write_file("mixed.txt", "a\nb\r\nc");
    auto mixed_stats = analyze_text(mixed, TextProbe {true, "ASCII", false});
    CHECK_EQ(mixed_stats->lines, 3u);
    CHECK(!mixed_stats->trailing_newline);
    CHECK(mixed_stats->line_endings.rfind("Mixed", 0) == 0);
}

// ------------------------------------------------------------------ magic

TEST(signature_detection) {
    auto detect = [](const std::string& s) {
        return detect_signature(reinterpret_cast<const unsigned char*>(s.data()), s.size());
    };
    CHECK_EQ(detect(std::string("\x89PNG\r\n\x1A\n\0\0", 10))->mime, "image/png");
    CHECK_EQ(detect("\xFF\xD8\xFF\xE0")->mime, "image/jpeg");
    CHECK_EQ(detect("%PDF-1.7\n")->mime, "application/pdf");
    CHECK_EQ(detect(std::string("PK\x03\x04", 4) + std::string(26, '\0') + "word/document.xml")->category, "Document");
    CHECK_EQ(detect(std::string("\x1F\x8B\x08\0", 4))->mime, "application/gzip");
    CHECK_EQ(detect("#!/usr/bin/env python3\nprint(1)\n")->description, "Script (python3)");
    CHECK_EQ(detect("<?xml version=\"1.0\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\"/>")->mime, "image/svg+xml");
    CHECK_EQ(detect(std::string("\0\0\0\x20" "ftypisom", 12))->mime, "video/mp4");
    CHECK_EQ(detect(std::string("\0\0\0\x18" "ftypheic", 12))->mime, "image/heic");
    CHECK(!detect("just some text"));
}

TEST(extension_mismatch) {
    const Signature png {"image/png", "PNG image", "Image", {".png"}};
    CHECK(extension_matches(png, "photo.png"));
    CHECK(extension_matches(png, "photo.PNG"));
    CHECK(extension_matches(png, "no_extension"));
    CHECK(!extension_matches(png, "photo.jpg"));
    CHECK_EQ(lookup_extension("main.cpp")->category, "Text");
    CHECK_EQ(lookup_extension("movie.MKV")->category, "Video");
    CHECK_EQ(lookup_extension(".gitignore")->category, "Text");
}

// ------------------------------------------------------------------ exif

TEST(exif_parsing_with_gps) {
    // Little-endian TIFF: IFD0 {Make, Orientation, GPS pointer}, GPS IFD {LatRef, Lat, LonRef, Lon}.
    std::vector<unsigned char> t(200, 0);
    auto put16 = [&](std::size_t o, unsigned v) { t[o] = v & 0xFF; t[o + 1] = (v >> 8) & 0xFF; };
    auto put32 = [&](std::size_t o, std::uint32_t v) { for (int i = 0; i < 4; ++i) t[o + i] = (v >> (8 * i)) & 0xFF; };
    t[0] = 'I'; t[1] = 'I'; put16(2, 42); put32(4, 8);
    put16(8, 3);
    put16(10, 0x010F); put16(12, 2); put32(14, 4); std::memcpy(&t[18], "ACM", 4);        // Make "ACM"
    put16(22, 0x0112); put16(24, 3); put32(26, 1); put16(30, 6);                         // Orientation 6
    put16(34, 0x8825); put16(36, 4); put32(38, 1); put32(42, 50);                        // GPS IFD @ 50
    put16(50, 4);
    put16(52, 1); put16(54, 2); put32(56, 2); t[60] = 'N';
    put16(64, 2); put16(66, 5); put32(68, 3); put32(72, 110);
    put16(76, 3); put16(78, 2); put32(80, 2); t[84] = 'W';
    put16(88, 4); put16(90, 5); put32(92, 3); put32(96, 140);
    // 50° 30' 0" N, 14° 15' 0" W
    put32(110, 50); put32(114, 1); put32(118, 30); put32(122, 1); put32(126, 0); put32(130, 1);
    put32(140, 14); put32(144, 1); put32(148, 15); put32(152, 1); put32(156, 0); put32(160, 1);

    const auto exif = parse_tiff_exif(t.data(), t.size());
    CHECK(exif.has_value());
    CHECK_EQ(*exif->make, "ACM");
    CHECK_EQ(*exif->orientation, 6);
    CHECK(exif->latitude && std::abs(*exif->latitude - 50.5) < 1e-9);
    CHECK(exif->longitude && std::abs(*exif->longitude + 14.25) < 1e-9);
}

TEST(exif_rejects_garbage) {
    std::vector<unsigned char> junk(64, 0xAB);
    CHECK(!parse_tiff_exif(junk.data(), junk.size()));
    // Valid header but IFD offset far outside the buffer.
    unsigned char header[8] = {'I', 'I', 42, 0, 0xFF, 0xFF, 0xFF, 0x7F};
    CHECK(!parse_tiff_exif(header, sizeof(header)));
}

// ------------------------------------------------------------------ cli

TEST(cli_parsing) {
    auto parse = [](std::vector<std::string> args) {
        std::vector<char*> argv;
        static std::vector<std::string> storage;
        storage = std::move(args);
        storage.insert(storage.begin(), "file-probe");
        for (auto& arg : storage) argv.push_back(arg.data());
        return parse_cli(static_cast<int>(argv.size()), argv.data());
    };

    auto basic = parse({"--json", "a", "b"});
    CHECK(basic.valid);
    CHECK(basic.json_output);
    CHECK_EQ(basic.paths.size(), 2u);

    auto hashes = parse({"--hash=md5,sha1", "x"});
    CHECK(hashes.valid && hashes.hashes.md5 && hashes.hashes.sha1 && !hashes.hashes.sha256);

    auto top = parse({"-n", "10", "--max-depth=3", "x"});
    CHECK(top.valid);
    CHECK_EQ(top.top_count, 10u);
    CHECK(top.max_depth == std::optional<std::size_t>(3));

    CHECK(!parse({"--hash=crc"}).valid);
    CHECK(!parse({"--verify=123", "x"}).valid);
    CHECK(!parse({"--unknown", "x"}).valid);
    CHECK(!parse({}).valid);
    CHECK(parse({"--", "-weird-name"}).paths.front() == "-weird-name");
    CHECK(parse({"--version"}).show_version);
}

// ------------------------------------------------------------------ collector

TEST(fifo_does_not_block) {
    const auto fifo = temp_dir() / "pipe";
    CHECK_EQ(mkfifo(fifo.c_str(), 0600), 0);
    alarm(5);  // the old implementation hung forever here
    Options options;
    const auto report = collect_report(fifo, options);
    alarm(0);
    CHECK_EQ(report.type, "Named Pipe (FIFO)");
    CHECK(!report.find_section("checksums"));
}

TEST(report_for_text_file) {
    const auto path = write_file("note.md", "# Ahoj\n\nČeský text.\n");
    Options options;
    options.extended = true;
    options.hashes = HashSelection {true, false, true};
    const auto report = collect_report(path, options);
    CHECK(report.exists);
    CHECK_EQ(report.type, "Text");
    CHECK_EQ(find_field(report, "content", "mime")->text, "text/markdown");
    CHECK_EQ(find_field(report, "text", "lines")->json, "3");
    CHECK(find_field(report, "checksums", "md5") != nullptr);
    CHECK(find_field(report, "checksums", "sha1") == nullptr);

    const std::string json = render_json(report, false);
    CHECK(json.find("\"type\":\"Text\"") != std::string::npos);
    CHECK(json.find("\"encoding\":\"UTF-8\"") != std::string::npos);
}

TEST(report_flags_wrong_extension) {
    const auto path = write_file("image.jpg", std::string("\x89PNG\r\n\x1A\n", 8) + std::string(32, '\0'));
    Options options;
    options.hashes = HashSelection {false, false, false};
    const auto report = collect_report(path, options);
    CHECK_EQ(report.type, "Image");
    bool warned = false;
    for (const auto& warning : report.warnings) warned |= warning.find("does not match") != std::string::npos;
    CHECK(warned);
}

TEST(verify_checksum) {
    const auto path = write_file("verify.txt", "abc");
    Options options;
    options.verify = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    CHECK(collect_report(path, options).verify_ok == std::optional<bool>(true));
    options.verify = "900150983cd24fb0d6963f7d28e17f72";  // MD5 of "abc"
    CHECK(collect_report(path, options).verify_ok == std::optional<bool>(true));
    options.verify = std::string(40, '0');
    CHECK(collect_report(path, options).verify_ok == std::optional<bool>(false));
}

TEST(directory_counts_hardlinks_once) {
    const auto dir = temp_dir() / "tree";
    std::filesystem::create_directories(dir / "sub");
    std::ofstream(dir / "a.bin", std::ios::binary) << std::string(1000, 'x');
    std::ofstream(dir / "sub" / "b.txt") << "hello";
    std::filesystem::create_hard_link(dir / "a.bin", dir / "sub" / "a-link.bin");
    std::filesystem::create_symlink("a.bin", dir / "link");

    Options options;
    options.extended = true;
    const auto report = collect_report(dir, options);
    CHECK_EQ(report.type, "Directory");
    CHECK_EQ(find_field(report, "directory", "files")->json, "3");
    CHECK_EQ(find_field(report, "directory", "totalBytes")->json, "1005");
    CHECK_EQ(find_field(report, "directory", "hardLinkDuplicates")->json, "1");
    CHECK_EQ(find_field(report, "directory", "symlinks")->json, "1");
}

TEST(missing_and_broken_paths) {
    Options options;
    const auto missing = collect_report(temp_dir() / "does-not-exist", options);
    CHECK(missing.error.has_value());

    const auto broken = temp_dir() / "dangling";
    std::filesystem::create_symlink("nowhere", broken);
    const auto report = collect_report(broken, options);
    CHECK(!report.error);
    CHECK_EQ(report.type, "Broken Symlink");
}

TEST(basic_view_is_compact) {
    const auto path = write_file("basic.txt", "hello\n");
    Options options;
    const auto report = collect_report(path, options);
    CHECK(report.find_section("general") != nullptr);
    CHECK(report.find_section("content") != nullptr);
    CHECK(report.find_section("text") == nullptr);
    CHECK(report.find_section("checksums") == nullptr);
    CHECK(find_field(report, "filesystem", "permissions") != nullptr);
    CHECK(find_field(report, "filesystem", "modified") != nullptr);
    CHECK(find_field(report, "filesystem", "allocatedBytes") != nullptr);
    CHECK(find_field(report, "filesystem", "inode") == nullptr);
    CHECK(find_field(report, "filesystem", "owner") == nullptr);

    options.hash_explicit = true;  // --hash still works without --extended
    CHECK(collect_report(path, options).find_section("checksums") != nullptr);

    options.hash_explicit = false;
    options.extended = true;
    const auto full = collect_report(path, options);
    CHECK(full.find_section("text") != nullptr);
    CHECK(find_field(full, "filesystem", "inode") != nullptr);
}

int main() {
    for (const auto& [name, fn] : registry()) {
        const int before = g_failures;
        fn();
        std::cout << (g_failures == before ? "  ok    " : "  FAIL  ") << name << "\n";
    }
    std::error_code ec;
    std::filesystem::remove_all(temp_dir(), ec);
    std::cout << "\n" << registry().size() << " tests, " << g_checks << " checks, " << g_failures << " failures\n";
    return g_failures == 0 ? 0 : 1;
}
