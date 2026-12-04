#include <cstring>
#include <ctime>
#include <fstream>
#include <algorithm>
#include "file_probe/utils.hpp"
#include "file_probe/formats.hpp"

namespace file_probe {

    namespace {
        // Random-access reader with bounds checking; never trusts offsets from the file.
        class FileReader {
        public:
            explicit FileReader(const std::filesystem::path& path) : file_(path, std::ios::binary) {
                if (file_) {
                    file_.seekg(0, std::ios::end);
                    size_ = static_cast<std::uint64_t>(file_.tellg());
                    file_.seekg(0, std::ios::beg);
                }
            }

            bool ok() const { return static_cast<bool>(file_); }
            std::uint64_t size() const { return size_; }

            bool read(std::uint64_t offset, void* out, std::size_t length) {
                if (offset > size_ || length > size_ - offset) {
                    return false;
                }
                file_.clear();
                file_.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
                file_.read(static_cast<char*>(out), static_cast<std::streamsize>(length));
                return static_cast<std::size_t>(file_.gcount()) == length;
            }

            std::vector<unsigned char> read_vector(std::uint64_t offset, std::size_t length) {
                if (offset > size_) {
                    return {};
                }
                length = static_cast<std::size_t>(std::min<std::uint64_t>(length, size_ - offset));
                std::vector<unsigned char> data(length);
                if (!read(offset, data.data(), length)) {
                    return {};
                }
                return data;
            }

        private:
            std::ifstream file_;
            std::uint64_t size_ = 0;
        };

        std::uint64_t read_uint(const unsigned char* data, std::size_t bytes, bool little_endian) {
            std::uint64_t value = 0;
            for (std::size_t i = 0; i < bytes; ++i) {
                const std::size_t shift = little_endian ? i * 8 : (bytes - 1 - i) * 8;
                value |= static_cast<std::uint64_t>(data[i]) << shift;
            }
            return value;
        }

        std::uint16_t le16(const unsigned char* data) { return static_cast<std::uint16_t>(read_uint(data, 2, true)); }
        std::uint32_t le32(const unsigned char* data) { return static_cast<std::uint32_t>(read_uint(data, 4, true)); }
        std::uint64_t le64(const unsigned char* data) { return read_uint(data, 8, true); }

        std::string ratio_text(std::uint64_t compressed, std::uint64_t uncompressed) {
            if (uncompressed == 0) {
                return "-";
            }
            const double saved = 100.0 * (1.0 - static_cast<double>(compressed) / static_cast<double>(uncompressed));
            return format_fixed(static_cast<double>(uncompressed) / static_cast<double>(std::max<std::uint64_t>(compressed, 1)), 2) +
                   ":1 (" + format_fixed(saved, 1) + " % saved)";
        }

        // ---------------------------------------------------------------- ELF

        std::string elf_machine(unsigned machine) {
            switch (machine) {
                case 2: return "SPARC";
                case 3: return "x86 (i386)";
                case 8: return "MIPS";
                case 20: return "PowerPC";
                case 21: return "PowerPC64";
                case 22: return "IBM S/390";
                case 40: return "ARM";
                case 43: return "SPARC V9";
                case 50: return "IA-64";
                case 62: return "x86-64";
                case 183: return "AArch64";
                case 243: return "RISC-V";
                case 247: return "eBPF";
                case 258: return "LoongArch";
                default: return "Unknown (" + std::to_string(machine) + ")";
            }
        }

        std::string elf_abi(unsigned abi) {
            switch (abi) {
                case 0: return "System V";
                case 3: return "GNU/Linux";
                case 6: return "Solaris";
                case 9: return "FreeBSD";
                case 12: return "OpenBSD";
                default: return "Other (" + std::to_string(abi) + ")";
            }
        }
    }

    std::optional<Section> inspect_elf(const std::filesystem::path& path, std::vector<std::string>& warnings) {
        FileReader reader(path);
        unsigned char ident[64] = {0};
        if (!reader.ok() || !reader.read(0, ident, 52) || std::memcmp(ident, "\x7F" "ELF", 4) != 0) {
            return std::nullopt;
        }

        const bool is64 = ident[4] == 2;
        const bool little = ident[5] == 1;
        if (is64 && !reader.read(0, ident, 64)) {
            return std::nullopt;
        }

        auto u16 = [&](const unsigned char* p) { return static_cast<unsigned>(read_uint(p, 2, little)); };
        auto u32 = [&](const unsigned char* p) { return static_cast<std::uint64_t>(read_uint(p, 4, little)); };
        auto uaddr = [&](const unsigned char* p) { return read_uint(p, is64 ? 8 : 4, little); };

        const unsigned type = u16(ident + 16);
        const unsigned machine = u16(ident + 18);
        const std::uint64_t entry = uaddr(ident + 24);
        const std::uint64_t phoff = uaddr(ident + (is64 ? 32 : 28));
        const std::uint64_t shoff = uaddr(ident + (is64 ? 40 : 32));
        const unsigned phentsize = u16(ident + (is64 ? 54 : 42));
        const unsigned phnum = u16(ident + (is64 ? 56 : 44));
        const unsigned shentsize = u16(ident + (is64 ? 58 : 46));
        const unsigned shnum = u16(ident + (is64 ? 60 : 48));
        const unsigned shstrndx = u16(ident + (is64 ? 62 : 50));

        Section section("executable", "Executable");
        section.add_string("format", "Format", std::string("ELF") + (is64 ? "64" : "32") + ", " + (little ? "little-endian" : "big-endian"));
        section.add_string("architecture", "Architecture", elf_machine(machine));
        section.add_string("abi", "OS/ABI", elf_abi(ident[7]));

        // Program headers: interpreter and dynamic segment presence.
        std::optional<std::string> interpreter;
        bool has_dynamic = false;
        if (phoff > 0 && phnum > 0 && phnum < 4096 && phentsize >= (is64 ? 56u : 32u)) {
            std::vector<unsigned char> ph(phentsize);
            for (unsigned i = 0; i < phnum; ++i) {
                if (!reader.read(phoff + static_cast<std::uint64_t>(i) * phentsize, ph.data(), phentsize)) {
                    break;
                }
                const std::uint64_t p_type = u32(ph.data());
                if (p_type == 2) {
                    has_dynamic = true;
                } else if (p_type == 3) {
                    const std::uint64_t offset = uaddr(ph.data() + (is64 ? 8 : 4));
                    const std::uint64_t filesz = uaddr(ph.data() + (is64 ? 32 : 16));
                    if (filesz > 0 && filesz < 4096) {
                        auto data = reader.read_vector(offset, static_cast<std::size_t>(filesz));
                        interpreter = trim(std::string(data.begin(), data.end()));
                    }
                }
            }
        }

        std::string kind;
        switch (type) {
            case 1: kind = "Relocatable object"; break;
            case 2: kind = "Executable"; break;
            case 3: kind = interpreter ? "Position-independent executable (PIE)" : "Shared library"; break;
            case 4: kind = "Core dump"; break;
            default: kind = "Unknown (" + std::to_string(type) + ")"; break;
        }
        section.add_string("kind", "Kind", kind);
        if (type == 2 || type == 3) {
            section.add_string("linking", "Linking", has_dynamic ? "Dynamic" : "Static");
        }
        if (interpreter) {
            section.add_string("interpreter", "Interpreter", *interpreter);
        }
        if (entry != 0) {
            char buffer[32];
            std::snprintf(buffer, sizeof(buffer), "0x%llx", static_cast<unsigned long long>(entry));
            section.add_string("entryPoint", "Entry Point", buffer);
        }

        // Section headers: symbols, debug info, needed libraries, build id.
        if (shoff == 0 || shnum == 0 || shnum > 65000 || shentsize < (is64 ? 64u : 40u) || shstrndx >= shnum) {
            section.add_bool("stripped", "Stripped", true);
            return section;
        }

        struct Shdr {
            std::uint64_t name, type, offset, size, link;
        };
        std::vector<Shdr> headers;
        headers.reserve(shnum);
        std::vector<unsigned char> sh(shentsize);
        for (unsigned i = 0; i < shnum; ++i) {
            if (!reader.read(shoff + static_cast<std::uint64_t>(i) * shentsize, sh.data(), shentsize)) {
                warnings.push_back("ELF section header table is truncated.");
                break;
            }
            Shdr header {};
            header.name = u32(sh.data());
            header.type = u32(sh.data() + 4);
            header.offset = uaddr(sh.data() + (is64 ? 24 : 16));
            header.size = uaddr(sh.data() + (is64 ? 32 : 20));
            header.link = u32(sh.data() + (is64 ? 40 : 24));
            headers.push_back(header);
        }
        if (shstrndx >= headers.size()) {
            return section;
        }

        const auto& strtab_header = headers[shstrndx];
        const auto names = reader.read_vector(strtab_header.offset, static_cast<std::size_t>(std::min<std::uint64_t>(strtab_header.size, 1 << 20)));
        auto section_name = [&](std::uint64_t offset) -> std::string {
            if (offset >= names.size()) {
                return {};
            }
            const auto* start = reinterpret_cast<const char*>(names.data() + offset);
            return std::string(start, strnlen(start, names.size() - offset));
        };

        bool has_symtab = false;
        bool has_debug = false;
        std::vector<std::string> needed;
        std::optional<std::string> build_id;

        for (const auto& header : headers) {
            const std::string name = section_name(header.name);
            if (header.type == 2) {
                has_symtab = true;
            }
            if (name.rfind(".debug_info", 0) == 0 || name == ".zdebug_info") {
                has_debug = true;
            }
            if (name == ".note.gnu.build-id" && header.size >= 16 && header.size < 256) {
                const auto note = reader.read_vector(header.offset, static_cast<std::size_t>(header.size));
                if (note.size() >= 16) {
                    const std::uint64_t namesz = u32(note.data());
                    const std::uint64_t descsz = u32(note.data() + 4);
                    const std::uint64_t desc_offset = 12 + ((namesz + 3) & ~3ULL);
                    if (desc_offset + descsz <= note.size()) {
                        std::string hex;
                        char byte[3];
                        for (std::uint64_t i = 0; i < descsz; ++i) {
                            std::snprintf(byte, sizeof(byte), "%02x", note[desc_offset + i]);
                            hex += byte;
                        }
                        build_id = hex;
                    }
                }
            }
            if (header.type == 6 && header.link < headers.size()) {  // SHT_DYNAMIC
                const auto& dynstr = headers[header.link];
                const auto strings = reader.read_vector(dynstr.offset, static_cast<std::size_t>(std::min<std::uint64_t>(dynstr.size, 4 << 20)));
                const auto dynamic = reader.read_vector(header.offset, static_cast<std::size_t>(std::min<std::uint64_t>(header.size, 1 << 20)));
                const std::size_t entry_size = is64 ? 16 : 8;
                for (std::size_t offset = 0; offset + entry_size <= dynamic.size(); offset += entry_size) {
                    const std::uint64_t tag = read_uint(dynamic.data() + offset, entry_size / 2, little);
                    const std::uint64_t value = read_uint(dynamic.data() + offset + entry_size / 2, entry_size / 2, little);
                    if (tag == 0) {
                        break;
                    }
                    if (tag == 1 && value < strings.size()) {  // DT_NEEDED
                        const auto* start = reinterpret_cast<const char*>(strings.data() + value);
                        needed.emplace_back(start, strnlen(start, strings.size() - value));
                    }
                }
            }
        }

        section.add_bool("stripped", "Stripped", !has_symtab);
        section.add_bool("debugInfo", "Debug Info", has_debug);
        if (build_id) {
            section.add_string("buildId", "Build ID", *build_id);
        }
        if (!needed.empty()) {
            section.add_list("neededLibraries", "Needed Libraries", needed);
        }
        return section;
    }

    // ---------------------------------------------------------------- ZIP

    std::optional<Section> inspect_zip(const std::filesystem::path& path, std::vector<std::string>& warnings) {
        FileReader reader(path);
        if (!reader.ok() || reader.size() < 22) {
            return std::nullopt;
        }

        // The end-of-central-directory record sits in the last 64 KiB + 22 bytes.
        const std::uint64_t tail_size = std::min<std::uint64_t>(reader.size(), 65535 + 22);
        const auto tail = reader.read_vector(reader.size() - tail_size, static_cast<std::size_t>(tail_size));
        std::optional<std::size_t> eocd;
        for (std::size_t i = tail.size() - 22 + 1; i-- > 0;) {
            if (tail[i] == 'P' && tail[i + 1] == 'K' && tail[i + 2] == 5 && tail[i + 3] == 6) {
                eocd = i;
                break;
            }
        }
        if (!eocd) {
            warnings.push_back("ZIP end-of-central-directory record not found (truncated or self-extracting archive?).");
            return std::nullopt;
        }

        const unsigned char* record = tail.data() + *eocd;
        std::uint64_t entries = le16(record + 10);
        std::uint64_t cd_size = le32(record + 12);
        std::uint64_t cd_offset = le32(record + 16);
        const std::uint16_t comment_length = le16(record + 20);
        std::string comment;
        if (*eocd + 22 + comment_length <= tail.size()) {
            comment.assign(reinterpret_cast<const char*>(record + 22), comment_length);
        }

        bool zip64 = false;
        if (entries == 0xFFFF || cd_size == 0xFFFFFFFF || cd_offset == 0xFFFFFFFF) {
            // ZIP64 locator precedes the EOCD record.
            if (*eocd >= 20) {
                const unsigned char* locator = record - 20;
                if (le32(locator) == 0x07064b50) {
                    const std::uint64_t z64_offset = le64(locator + 8);
                    unsigned char z64[56];
                    if (reader.read(z64_offset, z64, sizeof(z64)) && le32(z64) == 0x06064b50) {
                        zip64 = true;
                        entries = le64(z64 + 32);
                        cd_size = le64(z64 + 40);
                        cd_offset = le64(z64 + 48);
                    }
                }
            }
        }

        Section section("archive", "Archive");
        section.add_string("format", "Format", zip64 ? "ZIP64" : "ZIP");

        constexpr std::uint64_t kMaxCentralDirectory = 256ULL << 20;
        if (cd_size > kMaxCentralDirectory || cd_offset + cd_size > reader.size()) {
            section.add_uint("entries", "Entries", entries, format_thousands(entries));
            warnings.push_back("ZIP central directory is out of range; only the entry count is reported.");
            return section;
        }

        const auto directory = reader.read_vector(cd_offset, static_cast<std::size_t>(cd_size));
        std::uint64_t files = 0, directories = 0, compressed = 0, uncompressed = 0, encrypted = 0, parsed = 0;
        std::size_t offset = 0;
        while (offset + 46 <= directory.size() && le32(directory.data() + offset) == 0x02014b50) {
            const unsigned char* header = directory.data() + offset;
            const std::uint16_t flags = le16(header + 8);
            std::uint64_t comp = le32(header + 20);
            std::uint64_t uncomp = le32(header + 24);
            const std::uint16_t name_length = le16(header + 28);
            const std::uint16_t extra_length = le16(header + 30);
            const std::uint16_t comment_len = le16(header + 32);
            if (offset + 46 + name_length + extra_length + comment_len > directory.size()) {
                break;
            }
            const std::string name(reinterpret_cast<const char*>(header + 46), name_length);

            // ZIP64 extended information extra field.
            if (comp == 0xFFFFFFFF || uncomp == 0xFFFFFFFF) {
                std::size_t extra = 0;
                const unsigned char* extra_data = header + 46 + name_length;
                while (extra + 4 <= extra_length) {
                    const std::uint16_t id = le16(extra_data + extra);
                    const std::uint16_t size = le16(extra_data + extra + 2);
                    if (id == 0x0001 && extra + 4 + size <= extra_length) {
                        std::size_t field = extra + 4;
                        if (uncomp == 0xFFFFFFFF && field + 8 <= extra + 4u + size) {
                            uncomp = le64(extra_data + field);
                            field += 8;
                        }
                        if (comp == 0xFFFFFFFF && field + 8 <= extra + 4u + size) {
                            comp = le64(extra_data + field);
                        }
                        break;
                    }
                    extra += 4u + size;
                }
            }

            if (!name.empty() && name.back() == '/') {
                ++directories;
            } else {
                ++files;
                compressed += comp;
                uncompressed += uncomp;
            }
            if (flags & 0x1) {
                ++encrypted;
            }
            ++parsed;
            offset += 46u + name_length + extra_length + comment_len;
        }

        section.add_uint("entries", "Entries", entries, format_thousands(entries));
        section.add_uint("files", "Files", files, format_thousands(files));
        section.add_uint("directories", "Directories", directories, format_thousands(directories));
        section.add_uint("uncompressedBytes", "Uncompressed Size", uncompressed, format_size_detailed(uncompressed));
        section.add_uint("compressedBytes", "Compressed Size", compressed, format_size_detailed(compressed));
        section.add_string("compressionRatio", "Compression Ratio", ratio_text(compressed, uncompressed));
        section.add_bool("encrypted", "Encrypted", encrypted > 0);
        if (encrypted > 0 && encrypted < files) {
            section.add_uint("encryptedEntries", "Encrypted Entries", encrypted);
        }
        if (!comment.empty()) {
            section.add_string("comment", "Comment", trim(comment));
        }
        if (parsed != entries) {
            warnings.push_back("ZIP central directory lists " + std::to_string(entries) + " entries but " +
                               std::to_string(parsed) + " could be parsed.");
        }
        if (uncompressed > 0 && compressed > 0 && uncompressed / compressed > 1000) {
            warnings.push_back("Extremely high compression ratio - possible ZIP bomb.");
        }
        return section;
    }

    // ---------------------------------------------------------------- TAR

    namespace {
        std::optional<std::uint64_t> tar_number(const unsigned char* field, std::size_t length) {
            if (field[0] & 0x80) {
                // GNU base-256 encoding.
                std::uint64_t value = field[0] & 0x7F;
                for (std::size_t i = 1; i < length; ++i) {
                    value = (value << 8) | field[i];
                }
                return value;
            }
            std::uint64_t value = 0;
            bool any = false;
            for (std::size_t i = 0; i < length; ++i) {
                const unsigned char c = field[i];
                if (c == 0 || c == ' ') {
                    if (any) break;
                    continue;
                }
                if (c < '0' || c > '7') {
                    return std::nullopt;
                }
                value = value * 8 + (c - '0');
                any = true;
            }
            return value;
        }
    }

    std::optional<Section> inspect_tar(const std::filesystem::path& path, std::vector<std::string>& warnings) {
        FileReader reader(path);
        if (!reader.ok()) {
            return std::nullopt;
        }

        std::uint64_t files = 0, directories = 0, links = 0, others = 0, total = 0;
        std::uint64_t offset = 0;
        unsigned char header[512];
        constexpr std::uint64_t kMaxEntries = 5'000'000;
        std::uint64_t entries = 0;
        bool truncated = false;
        bool saw_end_marker = false;

        while (offset + 512 <= reader.size() && entries < kMaxEntries) {
            if (!reader.read(offset, header, sizeof(header))) {
                truncated = true;
                break;
            }
            if (std::all_of(header, header + 512, [](unsigned char c) { return c == 0; })) {
                saw_end_marker = true;
                break;  // end-of-archive marker
            }
            const auto size = tar_number(header + 124, 12);
            if (!size) {
                warnings.push_back("Invalid tar header at offset " + std::to_string(offset) + ".");
                break;
            }
            const char typeflag = static_cast<char>(header[156]);
            switch (typeflag) {
                case '0': case '\0': case '7': ++files; total += *size; break;
                case '5': ++directories; break;
                case '1': case '2': ++links; break;
                case 'x': case 'g': case 'L': case 'K': break;  // metadata records, not entries
                default: ++others; break;
            }
            if (typeflag != 'x' && typeflag != 'g' && typeflag != 'L' && typeflag != 'K') {
                ++entries;
            }
            const std::uint64_t data_blocks = (*size + 511) / 512;
            offset += 512 + data_blocks * 512;
        }
        // Data running past the end, or leftover bytes that are not a full header
        // and no end-of-archive marker: the archive was cut off.
        if (offset > reader.size() || (!saw_end_marker && offset < reader.size() && entries < kMaxEntries)) {
            truncated = true;
        }

        Section section("archive", "Archive");
        section.add_string("format", "Format", "tar");
        section.add_uint("entries", "Entries", entries, format_thousands(entries));
        section.add_uint("files", "Files", files, format_thousands(files));
        section.add_uint("directories", "Directories", directories, format_thousands(directories));
        if (links > 0) {
            section.add_uint("links", "Links", links, format_thousands(links));
        }
        if (others > 0) {
            section.add_uint("otherEntries", "Other Entries", others);
        }
        section.add_uint("contentBytes", "Content Size", total, format_size_detailed(total));
        if (truncated) {
            warnings.push_back("tar archive appears to be truncated.");
        }
        return section;
    }

    // ---------------------------------------------------------------- GZIP

    std::optional<Section> inspect_gzip(const std::filesystem::path& path, std::vector<std::string>& warnings) {
        FileReader reader(path);
        unsigned char header[10];
        if (!reader.ok() || reader.size() < 18 || !reader.read(0, header, sizeof(header)) || header[0] != 0x1F || header[1] != 0x8B) {
            return std::nullopt;
        }

        Section section("archive", "Archive");
        section.add_string("format", "Format", header[2] == 8 ? "gzip (deflate)" : "gzip (method " + std::to_string(header[2]) + ")");

        const unsigned char flags = header[3];
        const std::uint32_t mtime = le32(header + 4);
        std::uint64_t offset = 10;

        if (flags & 0x04) {  // FEXTRA
            unsigned char length[2];
            if (reader.read(offset, length, 2)) {
                offset += 2 + le16(length);
            }
        }
        if (flags & 0x08) {  // FNAME
            const auto data = reader.read_vector(offset, 1024);
            const auto end = std::find(data.begin(), data.end(), 0);
            const std::string name(data.begin(), end);
            if (!name.empty()) {
                section.add_string("originalName", "Original Name", name);
            }
            offset += name.size() + 1;
        }
        if (mtime != 0) {
            section.add_string("originalModified", "Original Modified", format_time(static_cast<std::time_t>(mtime)));
        }

        static const char* kOperatingSystems[] = {"FAT (MS-DOS)", "Amiga", "VMS", "Unix", "VM/CMS", "Atari TOS",
                                                  "HPFS (OS/2)", "Macintosh", "Z-System", "CP/M", "TOPS-20",
                                                  "NTFS (Windows)", "QDOS", "Acorn RISCOS"};
        const unsigned os = header[9];
        section.add_string("originOs", "Created On", os < 14 ? kOperatingSystems[os] : (os == 255 ? "Unknown" : std::to_string(os)));

        unsigned char trailer[4];
        if (reader.read(reader.size() - 4, trailer, 4)) {
            const std::uint64_t isize = le32(trailer);
            const bool reliable = reader.size() < (1ULL << 32);
            section.add_uint("uncompressedBytes", reliable ? "Uncompressed Size" : "Uncompressed Size (mod 4 GiB)",
                             isize, format_size_detailed(isize));
            if (reliable) {
                section.add_string("compressionRatio", "Compression Ratio", ratio_text(reader.size(), isize));
            }
        }
        (void)warnings;
        return section;
    }

    // ---------------------------------------------------------------- PDF

    std::optional<Section> inspect_pdf(const std::filesystem::path& path, std::vector<std::string>& warnings) {
        FileReader reader(path);
        if (!reader.ok()) {
            return std::nullopt;
        }
        const auto head = reader.read_vector(0, 1024);
        const std::string header(head.begin(), head.end());
        if (header.rfind("%PDF-", 0) != 0) {
            return std::nullopt;
        }

        Section section("document", "Document");
        std::size_t version_end = 5;
        while (version_end < header.size() && (std::isdigit(static_cast<unsigned char>(header[version_end])) || header[version_end] == '.')) {
            ++version_end;
        }
        section.add_string("pdfVersion", "PDF Version", header.substr(5, version_end - 5));
        section.add_bool("linearized", "Linearized (Fast Web View)", header.find("/Linearized") != std::string::npos);

        // The trailer (last few KiB) tells us about encryption and incremental updates.
        const std::uint64_t tail_size = std::min<std::uint64_t>(reader.size(), 16384);
        const auto tail = reader.read_vector(reader.size() - tail_size, static_cast<std::size_t>(tail_size));
        const std::string trailer(tail.begin(), tail.end());
        section.add_bool("encrypted", "Encrypted", trailer.find("/Encrypt") != std::string::npos);

        if (trailer.find("%%EOF") == std::string::npos) {
            warnings.push_back("PDF has no %%EOF marker near the end (truncated file?).");
        }

        // Page count: look for the largest /Count in the first megabytes (page tree root).
        // Files using compressed object streams may hide it; then nothing is reported.
        const auto body = reader.read_vector(0, 8 << 20);
        const std::string text(body.begin(), body.end());
        std::uint64_t pages = 0;
        std::size_t position = 0;
        while ((position = text.find("/Type", position)) != std::string::npos) {
            std::size_t cursor = position + 5;
            while (cursor < text.size() && (text[cursor] == ' ' || text[cursor] == '\n' || text[cursor] == '\r')) ++cursor;
            if (text.compare(cursor, 6, "/Pages") == 0) {
                const std::size_t dict_end = text.find(">>", cursor);
                const std::size_t dict_start = text.rfind("<<", position);
                const std::size_t count = text.find("/Count", dict_start == std::string::npos ? position : dict_start);
                if (count != std::string::npos && count < dict_end) {
                    pages = std::max<std::uint64_t>(pages, std::strtoull(text.c_str() + count + 6, nullptr, 10));
                }
            }
            position = cursor;
        }
        if (pages > 0) {
            section.add_uint("pages", "Pages", pages);
        }
        return section;
    }
}
