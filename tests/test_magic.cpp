#include "framework.hpp"
#include "file_probe/magic.hpp"

using namespace file_probe;

// String literal with embedded NUL bytes kept (std::string(const char*) stops at the first NUL).
#define BIN(literal) std::string(literal, sizeof(literal) - 1)

namespace {
    std::optional<Signature> detect(const std::string& s) {
        return detect_signature(reinterpret_cast<const unsigned char*>(s.data()), s.size());
    }

    std::string mime_of(const std::string& s) {
        const auto signature = detect(s);
        return signature ? signature->mime : "<none>";
    }

    std::string at_offset(std::size_t offset, const std::string& magic, std::size_t total = 0) {
        std::string data(std::max(total, offset + magic.size()), '\0');
        data.replace(offset, magic.size(), magic);
        return data;
    }
}

TEST(signature_detection_table) {
    struct Case {
        std::string data;
        std::string mime;
    };
    const std::vector<Case> cases = {
        {std::string("\x89PNG\r\n\x1A\n\0\0", 10), "image/png"},
        {BIN("\xFF\xD8\xFF\xE0"), "image/jpeg"},
        {BIN("GIF89a...."), "image/gif"},
        {std::string("BM\0\0\0\0\0\0\0\0\0\0\0\0\x28\0\0\0", 18), "image/bmp"},
        {std::string("II*\0", 4), "image/tiff"},
        {std::string("MM\0*", 4), "image/tiff"},
        {BIN("RIFF\0\0\0\0WEBPVP8 "), "image/webp"},
        {BIN("RIFF\0\0\0\0WAVEfmt "), "audio/wav"},
        {BIN("RIFF\0\0\0\0AVI LIST"), "video/x-msvideo"},
        {std::string("\0\0\0\x20" "ftypisom", 12), "video/mp4"},
        {std::string("\0\0\0\x18" "ftypheic", 12), "image/heic"},
        {std::string("\0\0\0\x1c" "ftypavif", 12), "image/avif"},
        {std::string("\0\0\0\x14" "ftypqt  ", 12), "video/quicktime"},
        {std::string("\0\0\0\x20" "ftypM4A ", 12), "audio/mp4"},
        {BIN("\x1A\x45\xDF\xA3\x01\0\0\0\0\0\0\x1F\x42\x82\x84webm"), "video/webm"},
        {BIN("\x1A\x45\xDF\xA3\x01\0\0\0\0\0\0\x1F\x42\x82\x88matroska"), "video/x-matroska"},
        {BIN("fLaC\0\0\0\x22"), "audio/flac"},
        {BIN("ID3\x04\0\0\0\0\0\0"), "audio/mpeg"},
        {BIN("\xFF\xFB\x90\x64"), "audio/mpeg"},
        {BIN("\xFF\xF1\x50\x80"), "audio/aac"},
        {BIN("MThd\0\0\0\x06"), "audio/midi"},
        {BIN("%PDF-1.7\n"), "application/pdf"},
        {BIN("{\\rtf1\\ansi"), "application/rtf"},
        {std::string("\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", 8), "application/x-ole-storage"},
        {BIN("Rar!\x1A\x07\x01\0"), "application/vnd.rar"},
        {BIN("7z\xBC\xAF\x27\x1C\0\x04"), "application/x-7z-compressed"},
        {std::string("\x1F\x8B\x08\0", 4), "application/gzip"},
        {BIN("BZh91AY&SY"), "application/x-bzip2"},
        {std::string("\xFD" "7zXZ\0", 6), "application/x-xz"},
        {BIN("\x28\xB5\x2F\xFD"), "application/zstd"},
        {BIN("!<arch>\ndebian-binary"), "application/vnd.debian.binary-package"},
        {BIN("!<arch>\nfoo.o/"), "application/x-archive"},
        {BIN("\xED\xAB\xEE\xDB\x03\0"), "application/x-rpm"},
        {at_offset(257, "ustar"), "application/x-tar"},
        {at_offset(0x8001, "CD001"), "application/x-iso9660-image"},
        {BIN("QFI\xFB\0\0\0\x03"), "application/x-qemu-disk"},
        {std::string("\x7F" "ELF\x02\x01\x01\0\0\0\0\0\0\0\0\0\x03\0", 18), "application/x-sharedlib"},
        {std::string("\x7F" "ELF\x02\x01\x01\0\0\0\0\0\0\0\0\0\x02\0", 18), "application/x-executable"},
        {std::string("\0asm\x01\0\0\0", 8), "application/wasm"},
        {std::string("\xCA\xFE\xBA\xBE\0\0\0\x34", 8), "application/java-vm"},
        {std::string("\xCA\xFE\xBA\xBE\0\0\0\x02", 8), "application/x-mach-binary"},
        {BIN("wOF2\0\x01\0\0"), "font/woff2"},
        {BIN("OTTO\0\x0A"), "font/otf"},
        {std::string("SQLite format 3\0", 16), "application/vnd.sqlite3"},
        {BIN("\xD4\xC3\xB2\xA1\x02\0\x04\0"), "application/vnd.tcpdump.pcap"},
        {BIN("d8:announce35:udp"), "application/x-bittorrent"},
        {BIN("-----BEGIN CERTIFICATE-----\nMII"), "application/x-pem-file"},
        {BIN("<?xml version=\"1.0\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\"/>"), "image/svg+xml"},
        {BIN("<?xml version=\"1.0\"?>\n<note/>"), "application/xml"},
        {BIN("\xEF\xBB\xBF  <!DOCTYPE html><html>"), "text/html"},
        {BIN("#!/bin/bash\necho hi\n"), "text/x-shellscript"},
        {BIN("#!/usr/bin/env -S node --flag\n"), "text/javascript"},
    };
    for (const auto& c : cases) {
        CHECK_EQ(mime_of(c.data), c.mime);
    }
}

TEST(signature_zip_family) {
    const std::string local = std::string("PK\x03\x04", 4) + std::string(26, '\0');
    CHECK_EQ(detect(local + "word/document.xml")->category, "Document");
    CHECK_CONTAINS(detect(local + "xl/workbook.xml")->mime, "spreadsheetml");
    CHECK_CONTAINS(detect(local + "ppt/presentation.xml")->mime, "presentationml");
    CHECK_EQ(detect(local + "META-INF/MANIFEST.MF")->mime, "application/java-archive");
    CHECK_EQ(detect(local + "AndroidManifest.xml")->mime, "application/vnd.android.package-archive");
    CHECK_EQ(detect(local + "mimetypeapplication/epub+zip")->mime, "application/epub+zip");
    CHECK_EQ(detect(local + "mimetypeapplication/vnd.oasis.opendocument.text")->mime, "application/vnd.oasis.opendocument.text");
    CHECK_EQ(detect(local + "plain.txt")->mime, "application/zip");
}

TEST(signature_script_interpreter) {
    CHECK_EQ(detect("#!/usr/bin/env python3\nprint(1)\n")->description, "Script (python3)");
    CHECK_EQ(detect("#!/usr/bin/python3 -u\n")->mime, "text/x-python");
    CHECK_EQ(detect("#!/bin/sh\n")->description, "Script (sh)");
    CHECK_EQ(detect("#!\n")->description, "Script (unknown)");
}

TEST(signature_no_false_positives) {
    CHECK(!detect(""));
    CHECK(!detect("just some text"));
    CHECK(!detect("BM is not a bitmap without a header"));
    CHECK(!detect("{\"json\": true}"));
    CHECK(!detect("P9 not netpbm"));
    // Truncated magic must not read past the buffer.
    CHECK(!detect("\x89PN"));
    CHECK_EQ(mime_of("RIFF"), "application/x-riff");  // generic container, not a guess
}

TEST(extension_mismatch) {
    const Signature png {"image/png", "PNG image", "Image", {".png"}};
    CHECK(extension_matches(png, "photo.png"));
    CHECK(extension_matches(png, "photo.PNG"));
    CHECK(extension_matches(png, "no_extension"));
    CHECK(!extension_matches(png, "photo.jpg"));
    const Signature script {"text/x-python", "Script", "Text", {}};
    CHECK(extension_matches(script, "anything.xyz"));
}

TEST(extension_lookup) {
    CHECK_EQ(lookup_extension("main.cpp")->category, "Text");
    CHECK_EQ(lookup_extension("movie.MKV")->category, "Video");
    CHECK_EQ(lookup_extension("song.flac")->mime, "audio/flac");
    CHECK_EQ(lookup_extension("index.ts")->mime, "text/x-typescript");
    CHECK_EQ(lookup_extension(".gitignore")->category, "Text");
    CHECK_EQ(lookup_extension("Makefile")->category, "Text");
    CHECK_EQ(lookup_extension("/some/dir/Dockerfile")->category, "Text");
    CHECK(!lookup_extension("file.unknownext"));
    CHECK(!lookup_extension("noextension"));
}
