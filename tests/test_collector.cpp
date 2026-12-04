#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include "framework.hpp"
#include "file_probe/collector.hpp"

using namespace file_probe;

namespace {
    Options extended_no_hash() {
        Options options;
        options.extended = true;
        options.hashes = HashSelection {false, false, false};
        return options;
    }
}

TEST(basic_view_is_compact) {
    const auto path = test::write_file("basic.txt", "hello\n");
    Options options;
    const auto report = collect_report(path, options);
    CHECK(report.find_section("general") != nullptr);
    CHECK(report.find_section("content") != nullptr);
    CHECK(report.find_section("text") == nullptr);
    CHECK(report.find_section("checksums") == nullptr);
    CHECK(test::find_field(report, "filesystem", "permissions") != nullptr);
    CHECK(test::find_field(report, "filesystem", "currentUserAccess") != nullptr);
    CHECK(test::find_field(report, "filesystem", "modified") != nullptr);
    CHECK(test::find_field(report, "filesystem", "allocatedBytes") != nullptr);
    CHECK(test::find_field(report, "filesystem", "inode") == nullptr);
    CHECK(test::find_field(report, "filesystem", "owner") == nullptr);
    CHECK(test::find_field(report, "filesystem", "accessed") == nullptr);

    options.hash_explicit = true;  // --hash still works without --extended
    CHECK(collect_report(path, options).find_section("checksums") != nullptr);

    options.hash_explicit = false;
    options.extended = true;
    const auto full = collect_report(path, options);
    CHECK(full.find_section("text") != nullptr);
    CHECK(full.find_section("checksums") != nullptr);
    CHECK(test::find_field(full, "filesystem", "inode") != nullptr);
    CHECK(test::find_field(full, "filesystem", "owner") != nullptr);
}

TEST(general_section_order) {
    const auto report = collect_report(test::write_file("order.txt", "x"), Options {});
    CHECK(!report.sections.empty());
    CHECK_EQ(report.sections.front().key, "general");
    CHECK_EQ(report.sections.front().fields.at(0).key, "name");
    CHECK_EQ(report.sections.front().fields.at(1).key, "type");
    CHECK_EQ(report.sections.back().key, "filesystem");
}

TEST(report_for_text_file) {
    const auto path = test::write_file("note.md", "# Ahoj\n\nČeský text.\n");
    Options options;
    options.extended = true;
    options.hashes = HashSelection {true, false, true};
    const auto report = collect_report(path, options);
    CHECK(report.exists);
    CHECK_EQ(report.type, "Text");
    CHECK_EQ(test::field_text(report, "content", "mime"), "text/markdown");
    CHECK_EQ(test::field_json(report, "text", "lines"), "3");
    CHECK(test::find_field(report, "checksums", "md5") != nullptr);
    CHECK(test::find_field(report, "checksums", "sha1") == nullptr);
}

TEST(report_flags_wrong_extension) {
    const auto path = test::write_file("image.jpg", std::string("\x89PNG\r\n\x1A\n", 8) + std::string(32, '\0'));
    const auto report = collect_report(path, extended_no_hash());
    CHECK_EQ(report.type, "Image");
    CHECK(test::has_warning(report.warnings, "does not match"));

    const auto text_as_png = collect_report(test::write_file("notes.png", "this is just text\n"), extended_no_hash());
    CHECK_EQ(text_as_png.type, "Text");
    CHECK(test::has_warning(text_as_png.warnings, "content is plain text"));
}

TEST(report_empty_and_script_files) {
    const auto empty = collect_report(test::write_file("empty.dat", ""), extended_no_hash());
    CHECK_EQ(empty.type, "Empty");
    CHECK_EQ(test::field_text(empty, "content", "mime"), "application/x-empty");

    const auto script = collect_report(test::write_file("run", "#!/bin/sh\necho hi\n"), extended_no_hash());
    CHECK_EQ(script.type, "Text");
    CHECK_EQ(test::field_text(script, "content", "description"), "Script (sh)");
    CHECK(script.find_section("text") != nullptr);
}

TEST(report_unknown_binary) {
    std::string data(1000, '\0');
    for (std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<char>((i * 7919) & 0xFF);
    const auto report = collect_report(test::write_file("blob.xyz", data), extended_no_hash());
    CHECK_EQ(report.type, "Binary");
    CHECK_EQ(test::field_text(report, "content", "mime"), "application/octet-stream");
}

TEST(report_elf_description) {
    const auto report = collect_report("/proc/self/exe", extended_no_hash());
    CHECK_EQ(report.type, "Executable");
    CHECK_CONTAINS(test::field_text(report, "content", "description"), "ELF ");
    CHECK(report.find_section("executable") != nullptr);
}

TEST(verify_checksum) {
    const auto path = test::write_file("verify.txt", "abc");
    Options options;
    options.verify = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    const auto ok = collect_report(path, options);
    CHECK(ok.verify_ok == std::optional<bool>(true));
    CHECK(test::find_field(ok, "checksums", "verify") != nullptr);
    options.verify = "900150983cd24fb0d6963f7d28e17f72";  // MD5 of "abc"
    CHECK(collect_report(path, options).verify_ok == std::optional<bool>(true));
    options.verify = std::string(40, '0');
    const auto bad = collect_report(path, options);
    CHECK(bad.verify_ok == std::optional<bool>(false));
    CHECK_CONTAINS(test::field_text(bad, "checksums", "verify"), "MISMATCH");

    options.verify = std::string(64, '0');
    const auto dir = collect_report(test::temp_dir(), options);
    CHECK(!dir.verify_ok);
    CHECK(test::has_warning(dir.warnings, "--verify ignored"));
}

TEST(fifo_does_not_block) {
    const auto fifo = test::temp_dir() / "pipe";
    CHECK_EQ(mkfifo(fifo.c_str(), 0600), 0);
    Options options;
    options.extended = true;
    options.hash_explicit = true;
    options.verify = std::string(64, '0');
    const auto report = collect_report(fifo, options);  // the runner aborts if this blocks
    CHECK_EQ(report.type, "Named Pipe (FIFO)");
    CHECK(!report.find_section("checksums"));
    CHECK(!report.find_section("content"));
}

TEST(socket_and_char_device) {
    const auto socket_path = test::temp_dir() / "sock";
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    std::strncpy(address.sun_path, socket_path.c_str(), sizeof(address.sun_path) - 1);
    if (fd >= 0 && ::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0) {
        CHECK_EQ(collect_report(socket_path, extended_no_hash()).type, "Socket");
    }
    if (fd >= 0) ::close(fd);

    const auto null_device = collect_report("/dev/null", extended_no_hash());
    CHECK_EQ(null_device.type, "Character Device");
    CHECK_EQ(test::field_text(null_device, "filesystem", "deviceNumber"), "1:3");
}

TEST(permissions_and_special_bits) {
    const auto path = test::write_file("suid.bin", "x");
    ::chmod(path.c_str(), 04755);
    const auto report = collect_report(path, extended_no_hash());
    CHECK_CONTAINS(test::field_text(report, "filesystem", "permissions"), "rwsr-xr-x");
    CHECK_CONTAINS(test::field_text(report, "filesystem", "permissions"), "4755");
    CHECK_CONTAINS(test::field_json(report, "filesystem", "specialBits"), "setuid");
    CHECK_EQ(test::field_json(report, "filesystem", "mode"), "\"4755\"");

    const auto open_file = test::write_file("world.txt", "x");
    ::chmod(open_file.c_str(), 0666);
    CHECK(test::has_warning(collect_report(open_file, Options {}).warnings, "World-writable"));

    const auto sticky = test::temp_dir() / "sticky";
    std::filesystem::create_directories(sticky);
    ::chmod(sticky.c_str(), 01777);
    CHECK(!test::has_warning(collect_report(sticky, Options {}).warnings, "World-writable"));
}

TEST(current_user_access) {
    const auto path = test::write_file("readonly.txt", "x");
    ::chmod(path.c_str(), 0444);
    const auto access = test::field_json(collect_report(path, Options {}), "filesystem", "currentUserAccess");
    if (geteuid() == 0) SKIP("running as root, access checks always pass");
    CHECK_EQ(access, "[\"read\"]");
}

TEST(sparse_file_detection) {
    const auto path = test::temp_dir() / "sparse.img";
    {
        std::ofstream(path, std::ios::binary) << "x";
    }
    std::filesystem::resize_file(path, 64ULL << 20);
    struct stat st {};
    ::stat(path.c_str(), &st);
    if (static_cast<std::uint64_t>(st.st_blocks) * 512 >= (64ULL << 20)) SKIP("filesystem does not support sparse files");
    CHECK_EQ(test::field_json(collect_report(path, extended_no_hash()), "filesystem", "sparse"), "true");
}

TEST(timestamps_present) {
    const auto path = test::write_file("time.txt", "x");
    const auto old_time = std::filesystem::file_time_type::clock::now() - std::chrono::hours(24 * 3);
    std::filesystem::last_write_time(path, old_time);
    const auto report = collect_report(path, extended_no_hash());
    CHECK_CONTAINS(test::field_text(report, "filesystem", "modified"), "3 days ago");
    CHECK(test::find_field(report, "filesystem", "accessed") != nullptr);
    CHECK(test::find_field(report, "filesystem", "changed") != nullptr);
}

TEST(symlink_chain_and_broken_links) {
    const auto dir = test::temp_dir() / "links";
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "target.txt") << "data";
    std::filesystem::create_symlink("target.txt", dir / "one");
    std::filesystem::create_symlink("one", dir / "two");
    std::filesystem::create_symlink("two", dir / "three");

    const auto report = collect_report(dir / "three", Options {});
    CHECK(report.is_symlink);
    CHECK_EQ(report.type, "Text");
    CHECK_EQ(test::field_text(report, "symlink", "target"), "two");
    CHECK_CONTAINS(test::field_text(report, "symlink", "chain"), " -> ");
    CHECK_CONTAINS(test::field_text(report, "symlink", "resolved"), "target.txt");
    CHECK_EQ(test::field_json(report, "symlink", "broken"), "false");

    std::filesystem::create_symlink("nowhere", dir / "dangling");
    std::filesystem::create_symlink("dangling", dir / "to-dangling");
    const auto broken = collect_report(dir / "to-dangling", Options {});
    CHECK(!broken.error);
    CHECK_EQ(broken.type, "Broken Symlink");
    CHECK_EQ(test::field_json(broken, "symlink", "broken"), "true");

    std::filesystem::create_symlink("loop-b", dir / "loop-a");
    std::filesystem::create_symlink("loop-a", dir / "loop-b");
    const auto loop = collect_report(dir / "loop-a", Options {});
    CHECK_EQ(loop.type, "Broken Symlink");
}

TEST(missing_paths) {
    const auto missing = collect_report(test::temp_dir() / "does-not-exist", Options {});
    CHECK(missing.error.has_value());
    CHECK(!missing.exists);
    CHECK(missing.sections.empty());
}

TEST(no_content_option) {
    Options options = extended_no_hash();
    options.content_analysis = false;
    const auto report = collect_report(test::write_file("skip.txt", "hello\n"), options);
    CHECK(report.find_section("content") != nullptr);  // type detection still runs
    CHECK(report.find_section("text") == nullptr);
}
