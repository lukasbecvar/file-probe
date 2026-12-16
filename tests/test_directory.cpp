#include <sys/stat.h>
#include "framework.hpp"
#include "file_probe/collector.hpp"

using namespace file_probe;

namespace
{
    std::filesystem::path make_tree(const std::string& name)
    {
        const auto dir = test::temp_dir() / name;
        std::filesystem::create_directories(dir / "a" / "b" / "c");
        std::ofstream(dir / "small.txt") << std::string(10, 's');
        std::ofstream(dir / "a" / "big.bin", std::ios::binary) << std::string(3000, 'b');
        std::ofstream(dir / "a" / "b" / "mid.bin", std::ios::binary) << std::string(200, 'm');
        std::ofstream(dir / "a" / "b" / "c" / "deep.txt") << std::string(20, 'd');
        std::ofstream(dir / "a" / "empty.log");
        return dir;
    }

    Options dir_options()
    {
        Options options;
        options.extended = true;
        return options;
    }
}

TEST(directory_counts_hardlinks_once)
{
    const auto dir = test::temp_dir() / "tree";
    std::filesystem::create_directories(dir / "sub");
    std::ofstream(dir / "a.bin", std::ios::binary) << std::string(1000, 'x');
    std::ofstream(dir / "sub" / "b.txt") << "hello";
    std::filesystem::create_hard_link(dir / "a.bin", dir / "sub" / "a-link.bin");
    std::filesystem::create_symlink("a.bin", dir / "link");
    const auto report = collect_report(dir, dir_options());
    CHECK_EQ(report.type, "Directory");
    CHECK_EQ(test::field_json(report, "directory", "files"), "3");
    CHECK_EQ(test::field_json(report, "directory", "totalBytes"), "1005");
    CHECK_EQ(test::field_json(report, "directory", "hardLinkDuplicates"), "1");
    CHECK_EQ(test::field_json(report, "directory", "symlinks"), "1");
    CHECK_EQ(test::field_json(report, "directory", "directories"), "1");
}

TEST(directory_scan_only_when_extended)
{
    const auto dir = make_tree("compact-tree");
    const auto report = collect_report(dir, Options {});
    CHECK_EQ(report.type, "Directory");
    const auto* directory = report.find_section("directory");
    CHECK(directory != nullptr);
    CHECK(test::find_field(report, "directory", "totalBytes") != nullptr);
    CHECK(test::find_field(report, "directory", "files") == nullptr);
    CHECK(test::find_field(report, "directory", "maxDepth") == nullptr);
}

TEST(directory_totals_and_depth)
{
    const auto report = collect_report(make_tree("full-tree"), dir_options());
    CHECK_EQ(test::field_json(report, "directory", "files"), "5");
    CHECK_EQ(test::field_json(report, "directory", "totalBytes"), "3230");
    CHECK_EQ(test::field_json(report, "directory", "emptyFiles"), "1");
    CHECK_EQ(test::field_json(report, "directory", "maxDepth"), "4");
    CHECK(test::find_field(report, "directory", "newestFile") != nullptr);
    CHECK(test::find_field(report, "directory", "oldestFile") != nullptr);
}

TEST(directory_max_depth_limit)
{
    Options options = dir_options();
    options.max_depth = 1;
    const auto report = collect_report(make_tree("limited-tree"), options);
    CHECK_EQ(test::field_json(report, "directory", "files"), "1");
    CHECK_CONTAINS(test::field_text(report, "directory", "maxDepth"), "limited");
}

TEST(directory_largest_files_order)
{
    Options options = dir_options();
    options.top_count = 2;
    const auto report = collect_report(make_tree("top-tree"), options);
    const auto* directory = report.find_section("directory");
    CHECK(directory != nullptr);
    if (!directory) return;
    const auto* largest = test::find_child(*directory, "largestFiles");
    CHECK(largest != nullptr);
    if (!largest) return;
    CHECK_EQ(largest->items.size(), 2u);
    CHECK_EQ(largest->items.at(0).find("bytes")->json, "3000");
    CHECK_EQ(largest->items.at(1).find("bytes")->json, "200");
    CHECK_CONTAINS(largest->items.at(0).find("path")->text, "big.bin");
    const auto* by_extension = test::find_child(*directory, "byExtension");
    CHECK(by_extension != nullptr);
    CHECK_EQ(by_extension ? by_extension->items.at(0).find("extension")->text : "", ".bin");
}

TEST(directory_top_zero_disables_lists)
{
    Options options = dir_options();
    options.top_count = 0;
    const auto report = collect_report(make_tree("no-top-tree"), options);
    const auto* directory = report.find_section("directory");
    CHECK(directory != nullptr);
    CHECK(directory && !test::find_child(*directory, "largestFiles"));
    CHECK(directory && !test::find_child(*directory, "byExtension"));
}

TEST(directory_empty)
{
    const auto dir = test::temp_dir() / "empty-dir";
    std::filesystem::create_directories(dir);
    const auto report = collect_report(dir, dir_options());
    CHECK_EQ(test::field_json(report, "directory", "files"), "0");
    CHECK_EQ(test::field_json(report, "directory", "totalBytes"), "0");
    CHECK(test::find_field(report, "directory", "newestFile") == nullptr);
}

TEST(directory_unreadable_subdirectory)
{
    if (geteuid() == 0) SKIP("running as root, permissions are not enforced");
    const auto dir = test::temp_dir() / "locked-tree";
    std::filesystem::create_directories(dir / "locked");
    std::ofstream(dir / "locked" / "secret.txt") << "x";
    std::ofstream(dir / "visible.txt") << "y";
    ::chmod((dir / "locked").c_str(), 0000);
    const auto report = collect_report(dir, dir_options());
    ::chmod((dir / "locked").c_str(), 0755);
    CHECK_EQ(test::field_json(report, "directory", "files"), "1");
}
