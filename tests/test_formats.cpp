#include "framework.hpp"
#include "file_probe/formats.hpp"

using namespace file_probe;
using test::Bytes;

namespace {
    struct ZipEntry {
        std::string name;
        std::string content;
        bool encrypted = false;
    };

    // Stored (uncompressed) ZIP; CRCs are not checked by the inspector.
    Bytes make_zip(const std::vector<ZipEntry>& entries, const std::string& comment = "") {
        Bytes local;
        Bytes central;
        for (const auto& entry : entries) {
            const auto offset = static_cast<std::uint32_t>(local.size());
            const unsigned flags = entry.encrypted ? 1 : 0;
            const auto size = static_cast<std::uint32_t>(entry.content.size());
            local.u32(0x04034b50).u16(20).u16(flags).u16(0).u16(0).u16(0).u32(0).u32(size).u32(size)
                .u16(static_cast<unsigned>(entry.name.size())).u16(0).str(entry.name).str(entry.content);
            central.u32(0x02014b50).u16(20).u16(20).u16(flags).u16(0).u16(0).u16(0).u32(0).u32(size).u32(size)
                .u16(static_cast<unsigned>(entry.name.size())).u16(0).u16(0).u16(0).u16(0).u32(0).u32(offset).str(entry.name);
        }
        Bytes zip = local;
        const auto cd_offset = static_cast<std::uint32_t>(zip.size());
        zip.append(central);
        zip.u32(0x06054b50).u16(0).u16(0).u16(static_cast<unsigned>(entries.size())).u16(static_cast<unsigned>(entries.size()))
            .u32(static_cast<std::uint32_t>(central.size())).u32(cd_offset).u16(static_cast<unsigned>(comment.size())).str(comment);
        return zip;
    }

    Bytes tar_header(const std::string& name, std::size_t size, char type) {
        Bytes h;
        h.str(name).fill(100 - name.size());
        h.str("0000644").u8(0).str("0001750").u8(0).str("0001750").u8(0);
        char octal[13];
        std::snprintf(octal, sizeof(octal), "%011o", static_cast<unsigned>(size));
        h.str(octal).u8(0);
        h.str("14712345670").u8(0);  // mtime
        h.str("        ");           // checksum (not validated)
        h.u8(static_cast<unsigned char>(type));
        h.fill(100);                 // linkname
        h.str("ustar").u8(0).str("00");
        h.fill(512 - h.size());
        return h;
    }

    Bytes make_tar() {
        Bytes tar;
        tar.append(tar_header("dir/", 0, '5'));
        tar.append(tar_header("dir/a.txt", 5, '0')).str("hello").fill(512 - 5);
        tar.append(tar_header("dir/b.bin", 700, '0')).fill(700, 'x').fill(1024 - 700);
        tar.append(tar_header("dir/link", 0, '2'));
        tar.fill(1024);
        return tar;
    }
}

TEST(zip_archive_summary) {
    std::vector<std::string> warnings;
    const auto path = test::write_bytes("archive.zip", make_zip({{"docs/", ""}, {"docs/a.txt", "hello"}, {"b.txt", "world!!"}}, "release 1").data);
    const auto section = inspect_zip(path, warnings);
    CHECK(section.has_value());
    if (!section) return;
    CHECK_EQ(section->find("format")->text, "ZIP");
    CHECK_EQ(section->find("entries")->json, "3");
    CHECK_EQ(section->find("files")->json, "2");
    CHECK_EQ(section->find("directories")->json, "1");
    CHECK_EQ(section->find("uncompressedBytes")->json, "12");
    CHECK_EQ(section->find("encrypted")->json, "false");
    CHECK_EQ(section->find("comment")->text, "release 1");
    CHECK(warnings.empty());
}

TEST(zip_encrypted_entries) {
    std::vector<std::string> warnings;
    const auto path = test::write_bytes("secret.zip", make_zip({{"a.txt", "aaaa", true}, {"b.txt", "bbbb", false}}).data);
    const auto section = inspect_zip(path, warnings);
    CHECK(section.has_value());
    CHECK_EQ(section->find("encrypted")->json, "true");
    CHECK_EQ(section->find("encryptedEntries")->json, "1");
}

TEST(zip_truncated) {
    std::vector<std::string> warnings;
    auto zip = make_zip({{"a.txt", "hello"}});
    zip.data.resize(zip.size() - 10);  // cut into the end-of-central-directory record
    CHECK(!inspect_zip(test::write_bytes("truncated.zip", zip.data), warnings));
    CHECK(test::has_warning(warnings, "end-of-central-directory"));
}

TEST(zip_bomb_warning) {
    // Central directory claiming 1 byte compressed to 10 GB.
    Bytes zip;
    zip.u32(0x04034b50).u16(20).u16(0).u16(8).u16(0).u16(0).u32(0).u32(1).u32(0xFFFFFFF0).u16(1).u16(0).str("x").str("?");
    const auto cd_offset = static_cast<std::uint32_t>(zip.size());
    Bytes central;
    central.u32(0x02014b50).u16(20).u16(20).u16(0).u16(8).u16(0).u16(0).u32(0).u32(1).u32(0xFFFFFFF0)
        .u16(1).u16(0).u16(0).u16(0).u16(0).u32(0).u32(0).str("x");
    zip.append(central);
    zip.u32(0x06054b50).u16(0).u16(0).u16(1).u16(1).u32(static_cast<std::uint32_t>(central.size())).u32(cd_offset).u16(0);
    std::vector<std::string> warnings;
    CHECK(inspect_zip(test::write_bytes("bomb.zip", zip.data), warnings).has_value());
    CHECK(test::has_warning(warnings, "ZIP bomb"));
}

TEST(tar_archive_summary) {
    std::vector<std::string> warnings;
    const auto section = inspect_tar(test::write_bytes("archive.tar", make_tar().data), warnings);
    CHECK(section.has_value());
    if (!section) return;
    CHECK_EQ(section->find("entries")->json, "4");
    CHECK_EQ(section->find("files")->json, "2");
    CHECK_EQ(section->find("directories")->json, "1");
    CHECK_EQ(section->find("links")->json, "1");
    CHECK_EQ(section->find("contentBytes")->json, "705");
    CHECK(warnings.empty());
}

TEST(tar_truncated) {
    auto tar = make_tar();
    tar.data.resize(512 * 3 + 100);  // cut inside b.bin's data
    std::vector<std::string> warnings;
    CHECK(inspect_tar(test::write_bytes("truncated.tar", tar.data), warnings).has_value());
    CHECK(test::has_warning(warnings, "truncated"));
}

TEST(gzip_summary) {
    const std::string payload = "hello gzip world\n";
    Bytes gz;
    gz.u8(0x1F).u8(0x8B).u8(8).u8(0x08).u32(1700000000).u8(0).u8(3).str("orig.txt").u8(0);
    // Deflate "stored" block: BFINAL=1, BTYPE=00, LEN, NLEN, data.
    gz.u8(0x01).u16(static_cast<unsigned>(payload.size())).u16(static_cast<unsigned>(~payload.size() & 0xFFFF)).str(payload);
    gz.u32(0).u32(static_cast<std::uint32_t>(payload.size()));
    std::vector<std::string> warnings;
    const auto section = inspect_gzip(test::write_bytes("orig.txt.gz", gz.data), warnings);
    CHECK(section.has_value());
    if (!section) return;
    CHECK_EQ(section->find("originalName")->text, "orig.txt");
    CHECK_EQ(section->find("originOs")->text, "Unix");
    CHECK_EQ(section->find("uncompressedBytes")->json, std::to_string(payload.size()));
    CHECK(section->find("originalModified") != nullptr);
    CHECK(!inspect_gzip(test::write_file("not.gz", "plain text, not gzip"), warnings));
}

TEST(pdf_summary) {
    const std::string pdf =
        "%PDF-1.7\n"
        "1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n"
        "2 0 obj << /Type /Pages /Kids [3 0 R 4 0 R 5 0 R] /Count 3 >> endobj\n"
        "3 0 obj << /Type /Page /Parent 2 0 R >> endobj\n"
        "trailer << /Root 1 0 R >>\n%%EOF\n";
    std::vector<std::string> warnings;
    const auto section = inspect_pdf(test::write_file("doc.pdf", pdf), warnings);
    CHECK(section.has_value());
    if (!section) return;
    CHECK_EQ(section->find("pdfVersion")->text, "1.7");
    CHECK_EQ(section->find("pages")->json, "3");
    CHECK_EQ(section->find("encrypted")->json, "false");
    CHECK_EQ(section->find("linearized")->json, "false");
    CHECK(warnings.empty());
}

TEST(pdf_encrypted_and_truncated) {
    std::vector<std::string> warnings;
    const auto encrypted = inspect_pdf(test::write_file("enc.pdf", "%PDF-2.0\ntrailer << /Encrypt 9 0 R >>\n%%EOF"), warnings);
    CHECK_EQ(encrypted->find("encrypted")->json, "true");
    CHECK_EQ(encrypted->find("pdfVersion")->text, "2.0");
    CHECK(warnings.empty());
    inspect_pdf(test::write_file("cut.pdf", "%PDF-1.4\n1 0 obj"), warnings);
    CHECK(test::has_warning(warnings, "%%EOF"));
    CHECK(!inspect_pdf(test::write_file("fake.pdf", "hello"), warnings));
}

TEST(elf_inspects_own_binary) {
    std::vector<std::string> warnings;
    const auto section = inspect_elf("/proc/self/exe", warnings);
    CHECK(section.has_value());
    if (!section) return;
    CHECK_CONTAINS(section->find("format")->text, "ELF64");
#if defined(__x86_64__)
    CHECK_EQ(section->find("architecture")->text, "x86-64");
#elif defined(__aarch64__)
    CHECK_EQ(section->find("architecture")->text, "AArch64");
#endif
    const bool has_interpreter = section->find("interpreter") != nullptr;
    CHECK_EQ(section->find("linking")->text, has_interpreter ? "Dynamic" : "Static");
    CHECK(section->find("stripped") != nullptr);
    if (has_interpreter) {
        CHECK(section->find("neededLibraries") != nullptr);
        CHECK_CONTAINS(section->find("neededLibraries")->text, "libc");
    }
}

TEST(elf_rejects_garbage) {
    std::vector<std::string> warnings;
    CHECK(!inspect_elf(test::write_file("not-elf", "hello world, definitely not ELF"), warnings));
    // Valid magic, garbage everywhere else, absurd offsets.
    Bytes elf;
    elf.str("\x7F" "ELF").u8(2).u8(1).u8(1).fill(9).u16(2).u16(62).u32(1);
    elf.fill(8, 0xFF).fill(8, 0xFF).fill(8, 0xFF).u32(0).u16(64).u16(56).u16(65535).u16(64).u16(65535).u16(65534);
    const auto section = inspect_elf(test::write_bytes("broken-elf", elf.data), warnings);
    CHECK(section.has_value());  // header is readable, tables are ignored safely
}
