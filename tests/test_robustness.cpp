// Feeds randomly corrupted files with real format signatures through the whole pipeline.
// Most valuable in the sanitizer build (compiler/build.sh --local --debug), where any
// out-of-bounds read in a parser is reported.
#include "framework.hpp"
#include "file_probe/render.hpp"
#include "file_probe/formats.hpp"
#include "file_probe/image.hpp"
#include "file_probe/collector.hpp"

using namespace file_probe;

namespace {
    struct Rng {
        std::uint64_t state;
        std::uint64_t next() {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            return state;
        }
        std::size_t below(std::size_t limit) { return limit == 0 ? 0 : static_cast<std::size_t>(next() % limit); }
    };

    const std::vector<std::pair<std::size_t, std::string>>& prefixes() {
        static const std::vector<std::pair<std::size_t, std::string>> list = {
            {0, std::string("\x89PNG\r\n\x1A\n", 8)},
            {0, std::string("\xFF\xD8\xFF\xE1\x00\x40" "Exif\0\0II*\0\x08\0\0\0", 20)},
            {0, std::string("II*\0\x08\0\0\0", 8)},
            {0, std::string("MM\0*\0\0\0\x08", 8)},
            {0, std::string("PK\x03\x04", 4)},
            {0, std::string("PK\x05\x06", 4)},
            {0, std::string("\x1F\x8B\x08\x08", 4)},
            {0, "%PDF-1.5\n"},
            {0, std::string("\x7F" "ELF\x02\x01\x01\0", 8)},
            {0, std::string("\x7F" "ELF\x01\x02\x01\0", 8)},
            {257, "ustar"},
            {0, std::string("RIFF\0\0\0\0WEBPVP8X", 16)},
            {0, std::string("RIFF\0\0\0\0WAVEfmt ", 16)},
            {0, std::string("\0\0\0\x18" "ftypisom", 12)},
            {0, "\x1A\x45\xDF\xA3"},
            {0, std::string("OggS\0\x02", 6)},
            {0, "fLaC"},
            {0, std::string("ID3\x04\0", 5)},
            {0, "BM"},
            {0, "#!/usr/bin/env "},
            {0, "\xEF\xBB\xBF"},
            {0, "\xFF\xFE"},
        };
        return list;
    }

    std::string corrupted_file(Rng& rng, const std::pair<std::size_t, std::string>& prefix) {
        const std::size_t size = prefix.first + prefix.second.size() + rng.below(6000);
        std::string data(size, '\0');
        const bool mostly_zero = rng.below(3) == 0;  // zeros hit "valid but empty" code paths
        for (auto& c : data) c = mostly_zero && rng.below(8) ? '\0' : static_cast<char>(rng.next() & 0xFF);
        data.replace(prefix.first, prefix.second.size(), prefix.second);
        return data;
    }
}

TEST(random_corrupted_files_full_pipeline) {
    Rng rng {0x9E3779B97F4A7C15ULL};
    Options options;
    options.extended = true;
    options.hashes = HashSelection {true, true, true};
    int files = 0;
    for (const auto& prefix : prefixes()) {
        for (int round = 0; round < 12; ++round) {
            const auto path = test::write_file("fuzz/case-" + std::to_string(files++) + ".bin", corrupted_file(rng, prefix));
            const auto report = collect_report(path, options);
            CHECK(report.exists);
            const auto json = render_json(report, false);
            CHECK(test::is_valid_json(json));
            std::ostringstream text;
            render_text(text, report, true);
            CHECK(!text.str().empty());
        }
    }
    CHECK(files > 200);
}

TEST(random_inputs_direct_parsers) {
    Rng rng {42};
    for (int round = 0; round < 300; ++round) {
        std::vector<unsigned char> data(rng.below(512) + 8);
        for (auto& b : data) b = static_cast<unsigned char>(rng.next());
        data[0] = round % 2 ? 'I' : 'M';
        data[1] = data[0];
        data[2] = round % 2 ? 42 : 0;
        data[3] = round % 2 ? 0 : 42;
        (void)parse_tiff_exif(data.data(), data.size());
        (void)parse_tiff_exif(data.data(), round % 9);  // truncated buffers
    }
    std::vector<std::string> warnings;
    for (int round = 0; round < 60; ++round) {
        const auto& prefix = prefixes()[static_cast<std::size_t>(round) % prefixes().size()];
        const auto path = test::write_file("fuzz/parser-" + std::to_string(round), corrupted_file(rng, prefix));
        (void)inspect_zip(path, warnings);
        (void)inspect_tar(path, warnings);
        (void)inspect_gzip(path, warnings);
        (void)inspect_pdf(path, warnings);
        (void)inspect_elf(path, warnings);
        (void)probe_image(path);
        (void)read_exif(path);
    }
    CHECK(true);  // reaching this point without crashing is the test
}

TEST(truncated_prefixes) {
    // Every prefix cut at every length: parsers must handle files shorter than their headers.
    Options options;
    options.extended = true;
    options.hashes = HashSelection {false, false, false};
    int count = 0;
    for (const auto& prefix : prefixes()) {
        const std::string full = std::string(prefix.first, '\0') + prefix.second;
        for (std::size_t length = 1; length <= full.size(); length += (length < 16 ? 1 : 37)) {
            const auto path = test::write_file("fuzz/trunc-" + std::to_string(count++), full.substr(0, length));
            CHECK(test::is_valid_json(render_json(collect_report(path, options), false)));
        }
    }
}
