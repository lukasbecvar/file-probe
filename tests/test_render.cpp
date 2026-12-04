#include "framework.hpp"
#include "file_probe/render.hpp"
#include "file_probe/collector.hpp"

using namespace file_probe;

namespace {
    std::string text_of(const Report& report, bool color) {
        std::ostringstream out;
        render_text(out, report, color);
        return out.str();
    }

    Options extended() {
        Options options;
        options.extended = true;
        options.hashes = HashSelection {true, true, true};
        return options;
    }
}

TEST(json_validator_self_check) {
    CHECK(test::is_valid_json("{}"));
    CHECK(test::is_valid_json("[1,-2.5e3,\"a\\u00e9\",true,false,null,{\"k\":[]}]"));
    CHECK(!test::is_valid_json("{,}"));
    CHECK(!test::is_valid_json("[1,]"));
    CHECK(!test::is_valid_json("{\"a\":1"));
    CHECK(!test::is_valid_json("\"raw\ncontrol\""));
    CHECK(!test::is_valid_json("01"));
    CHECK(!test::is_valid_json("{} trailing"));
}

TEST(json_output_is_valid_for_many_reports) {
    const auto dir = test::temp_dir() / "json-tree";
    std::filesystem::create_directories(dir / "sub");
    std::ofstream(dir / "a.txt") << "Příliš žluťoučký kůň\n";
    std::ofstream(dir / "sub" / "b.bin", std::ios::binary) << std::string("\x00\x01\x02\xff", 4);
    std::filesystem::create_symlink("a.txt", dir / "link");
    std::filesystem::create_symlink("missing", dir / "broken");

    const std::vector<std::filesystem::path> paths = {
        dir, dir / "a.txt", dir / "sub" / "b.bin", dir / "link", dir / "broken", dir / "nope", "/dev/null", "/proc/self/exe"};
    std::vector<Report> reports;
    for (const auto& path : paths) {
        for (bool is_extended : {false, true}) {
            Options options = is_extended ? extended() : Options {};
            const auto report = collect_report(path, options);
            const auto compact = render_json(report, false);
            const auto pretty = render_json(report, true);
            CHECK(test::is_valid_json(compact));
            CHECK(test::is_valid_json(pretty));
            if (!test::is_valid_json(compact)) std::cerr << "        json: " << compact.substr(0, 300) << "\n";
            reports.push_back(report);
        }
    }
    const auto document = render_json_document(reports, true);
    CHECK(test::is_valid_json(document));
    CHECK_EQ(document.front(), '[');
    CHECK_EQ(render_json_document({reports.front()}, false).front(), '{');
}

TEST(json_structure) {
    const auto report = collect_report(test::write_file("structure.txt", "hello\n"), extended());
    const auto json = render_json(report, false);
    CHECK_CONTAINS(json, "\"path\":");
    CHECK_CONTAINS(json, "\"type\":\"Text\"");
    CHECK_CONTAINS(json, "\"exists\":true");
    CHECK_CONTAINS(json, "\"content\":{");
    CHECK_CONTAINS(json, "\"filesystem\":{");
    CHECK_CONTAINS(json, "\"checksums\":{");
    CHECK_CONTAINS(json, "\"warnings\":[]");
    CHECK(json.find("\"general\"") == std::string::npos);  // folded into the top level
    CHECK(json.find('\n') == std::string::npos);

    const auto pretty = render_json(report, true);
    CHECK_CONTAINS(pretty, "\n  \"path\": ");
}

TEST(json_missing_path) {
    const auto json = render_json(collect_report(test::temp_dir() / "gone", Options {}), false);
    CHECK(test::is_valid_json(json));
    CHECK_CONTAINS(json, "\"exists\":false");
    CHECK_CONTAINS(json, "\"type\":\"Missing\"");
    CHECK_CONTAINS(json, "\"error\":");
}

TEST(text_output_sections) {
    const auto report = collect_report(test::write_file("render.txt", "hello\n"), extended());
    const auto text = text_of(report, false);
    CHECK_CONTAINS(text, "── ");
    CHECK_CONTAINS(text, "General\n");
    CHECK_CONTAINS(text, "  Type:");
    CHECK_CONTAINS(text, "Checksums\n");
    CHECK_CONTAINS(text, "SHA-256:");
    CHECK_CONTAINS(text, "Filesystem\n");
    CHECK(text.find("\033[") == std::string::npos);
    CHECK(text.find("\"mode\"") == std::string::npos);  // JSON-only fields are hidden
}

TEST(text_output_colors) {
    const auto report = collect_report(test::write_file("color.txt", "x"), Options {});
    CHECK_CONTAINS(text_of(report, true), "\033[");
    CHECK_CONTAINS(text_of(report, true), "\033[0m");
}

TEST(text_output_sanitizes_control_characters) {
    // File names may contain escape sequences; they must not reach the terminal.
    const auto path = test::write_file(std::string("evil\033[2Jname\n.txt"), "x");
    const auto text = text_of(collect_report(path, Options {}), false);
    CHECK(text.find('\033') == std::string::npos);
    CHECK_CONTAINS(text, "evil?[2Jname?.txt");
}

TEST(text_output_warnings_and_errors) {
    const auto mismatch = collect_report(test::write_file("warn.jpg", std::string("\x89PNG\r\n\x1A\n", 8) + std::string(16, '\0')), Options {});
    const auto text = text_of(mismatch, false);
    CHECK_CONTAINS(text, "Warnings\n");
    CHECK_CONTAINS(text, "! Extension");

    const auto missing = text_of(collect_report(test::temp_dir() / "absent", Options {}), false);
    CHECK_CONTAINS(missing, "Error: ");
    CHECK(missing.find("General") == std::string::npos);
}

TEST(text_output_directory_tables) {
    const auto dir = test::temp_dir() / "table-tree";
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "one.bin", std::ios::binary) << std::string(5000, 'x');
    std::ofstream(dir / "two.txt") << "y";
    Options options;
    options.extended = true;
    const auto text = text_of(collect_report(dir, options), false);
    CHECK_CONTAINS(text, "Largest Files\n");
    CHECK_CONTAINS(text, "By Extension\n");
    CHECK_CONTAINS(text, "one.bin");
    // Sizes are right-aligned in the first column.
    CHECK_CONTAINS(text, "  4.88 KiB  one.bin");
}
