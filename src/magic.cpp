#include <cctype>
#include <cstring>
#include <algorithm>
#include <unordered_map>
#include "file_probe/magic.hpp"
#include "file_probe/utils.hpp"

namespace file_probe {

    namespace {
        struct Probe {
            const unsigned char* data;
            std::size_t size;

            bool has(std::size_t offset, const void* bytes, std::size_t length) const {
                return offset + length <= size && std::memcmp(data + offset, bytes, length) == 0;
            }

            bool has(std::size_t offset, const char* text) const {
                return has(offset, text, std::strlen(text));
            }

            unsigned char at(std::size_t offset) const {
                return offset < size ? data[offset] : 0;
            }

            std::uint32_t be32(std::size_t offset) const {
                if (offset + 4 > size) {
                    return 0;
                }
                return (static_cast<std::uint32_t>(data[offset]) << 24) |
                       (static_cast<std::uint32_t>(data[offset + 1]) << 16) |
                       (static_cast<std::uint32_t>(data[offset + 2]) << 8) | data[offset + 3];
            }

            std::uint32_t le32(std::size_t offset) const {
                if (offset + 4 > size) {
                    return 0;
                }
                return (static_cast<std::uint32_t>(data[offset + 3]) << 24) |
                       (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
                       (static_cast<std::uint32_t>(data[offset + 1]) << 8) | data[offset];
            }

            bool contains(const char* needle, std::size_t limit) const {
                const std::size_t needle_length = std::strlen(needle);
                const std::size_t end = std::min(size, limit);
                if (needle_length == 0 || needle_length > end) {
                    return false;
                }
                const auto* found = std::search(data, data + end, needle, needle + needle_length);
                return found != data + end;
            }

            // Case-insensitive prefix match after skipping leading whitespace and a UTF-8 BOM.
            bool starts_with_text(const char* text) const {
                std::size_t offset = 0;
                if (has(0, "\xEF\xBB\xBF")) {
                    offset = 3;
                }
                while (offset < size && std::isspace(data[offset])) {
                    ++offset;
                }
                const std::size_t length = std::strlen(text);
                if (offset + length > size) {
                    return false;
                }
                for (std::size_t i = 0; i < length; ++i) {
                    if (std::tolower(data[offset + i]) != std::tolower(static_cast<unsigned char>(text[i]))) {
                        return false;
                    }
                }
                return true;
            }
        };

        Signature sig(const char* mime, const char* description, const char* category,
                      std::vector<std::string> extensions = {}) {
            return Signature {mime, description, category, std::move(extensions)};
        }

        const std::vector<std::string> kZipFamily = {
            ".zip", ".jar", ".war", ".ear", ".apk", ".aab", ".ipa", ".xpi", ".whl", ".nupkg", ".docx", ".xlsx",
            ".pptx", ".odt", ".ods", ".odp", ".odg", ".epub", ".kmz", ".3mf", ".vsix", ".cbz", ".crx", ".appx",
            ".msix", ".xps", ".oxps", ".sketch", ".usdz"};

        std::optional<Signature> detect_zip(const Probe& probe) {
            // ODF and EPUB store an uncompressed "mimetype" entry first.
            if (probe.has(30, "mimetype")) {
                if (probe.has(38, "application/epub+zip")) {
                    return sig("application/epub+zip", "EPUB e-book", "Document", {".epub"});
                }
                if (probe.has(38, "application/vnd.oasis.opendocument.text")) {
                    return sig("application/vnd.oasis.opendocument.text", "OpenDocument text", "Document",
                               {".odt", ".ott"});
                }
                if (probe.has(38, "application/vnd.oasis.opendocument.spreadsheet")) {
                    return sig("application/vnd.oasis.opendocument.spreadsheet", "OpenDocument spreadsheet",
                               "Document", {".ods", ".ots"});
                }
                if (probe.has(38, "application/vnd.oasis.opendocument.presentation")) {
                    return sig("application/vnd.oasis.opendocument.presentation", "OpenDocument presentation",
                               "Document", {".odp", ".otp"});
                }
                if (probe.has(38, "application/vnd.oasis.opendocument.graphics")) {
                    return sig("application/vnd.oasis.opendocument.graphics", "OpenDocument drawing", "Document",
                               {".odg", ".otg"});
                }
            }

            constexpr std::size_t kScan = 8192;
            if (probe.contains("word/", kScan)) {
                return sig("application/vnd.openxmlformats-officedocument.wordprocessingml.document",
                           "Microsoft Word document (OOXML)", "Document", {".docx", ".docm", ".dotx", ".dotm"});
            }
            if (probe.contains("xl/", kScan)) {
                return sig("application/vnd.openxmlformats-officedocument.spreadsheetml.sheet",
                           "Microsoft Excel spreadsheet (OOXML)", "Document", {".xlsx", ".xlsm", ".xltx", ".xltm"});
            }
            if (probe.contains("ppt/", kScan)) {
                return sig("application/vnd.openxmlformats-officedocument.presentationml.presentation",
                           "Microsoft PowerPoint presentation (OOXML)", "Document",
                           {".pptx", ".pptm", ".potx", ".ppsx"});
            }
            if (probe.contains("AndroidManifest.xml", kScan) || probe.contains("classes.dex", kScan)) {
                return sig("application/vnd.android.package-archive", "Android package", "Archive",
                           {".apk", ".aab", ".zip"});
            }
            if (probe.contains("META-INF/MANIFEST.MF", kScan)) {
                return sig("application/java-archive", "Java archive", "Archive", {".jar", ".war", ".ear", ".zip"});
            }
            return sig("application/zip", "ZIP archive", "Archive", kZipFamily);
        }

        std::optional<Signature> detect_iso_bmff(const Probe& probe) {
            if (!probe.has(4, "ftyp")) {
                return std::nullopt;
            }
            const std::string brand(reinterpret_cast<const char*>(probe.data + 8), std::min<std::size_t>(4, probe.size - 8));
            if (brand == "avif" || brand == "avis") {
                return sig("image/avif", "AVIF image", "Image", {".avif"});
            }
            if (brand == "heic" || brand == "heix" || brand == "heim" || brand == "heis" || brand == "hevc" ||
                brand == "hevx" || brand == "mif1" || brand == "msf1") {
                return sig("image/heic", "HEIF/HEIC image", "Image", {".heic", ".heif", ".hif", ".avif"});
            }
            if (brand == "crx ") {
                return sig("image/x-canon-cr3", "Canon CR3 raw image", "Image", {".cr3"});
            }
            if (brand == "qt  ") {
                return sig("video/quicktime", "QuickTime movie", "Video", {".mov", ".qt", ".mp4"});
            }
            if (brand == "M4A " || brand == "M4B " || brand == "M4P ") {
                return sig("audio/mp4", "MPEG-4 audio", "Audio", {".m4a", ".m4b", ".m4p", ".mp4", ".aac"});
            }
            if (brand.rfind("3g", 0) == 0) {
                return sig("video/3gpp", "3GPP multimedia", "Video", {".3gp", ".3g2", ".mp4"});
            }
            if (brand == "f4v ") {
                return sig("video/x-f4v", "Flash MP4 video", "Video", {".f4v", ".mp4"});
            }
            return sig("video/mp4", "MPEG-4 video", "Video",
                       {".mp4", ".m4v", ".m4a", ".m4b", ".mov", ".3gp", ".f4v", ".mp4v", ".ismv"});
        }

        std::optional<Signature> detect_riff(const Probe& probe) {
            if (!probe.has(0, "RIFF")) {
                return std::nullopt;
            }
            if (probe.has(8, "WEBP")) return sig("image/webp", "WebP image", "Image", {".webp"});
            if (probe.has(8, "WAVE")) return sig("audio/wav", "WAVE audio", "Audio", {".wav", ".wave"});
            if (probe.has(8, "AVI ")) return sig("video/x-msvideo", "AVI video", "Video", {".avi", ".divx"});
            if (probe.has(8, "ACON")) return sig("application/x-navi-animation", "Windows animated cursor", "Image", {".ani"});
            return sig("application/x-riff", "RIFF container", "Binary");
        }

        std::optional<Signature> detect_ogg(const Probe& probe) {
            if (probe.has(28, "OpusHead")) return sig("audio/opus", "Opus audio (Ogg)", "Audio", {".opus", ".ogg", ".oga"});
            if (probe.has(28, "\x01vorbis")) return sig("audio/ogg", "Vorbis audio (Ogg)", "Audio", {".ogg", ".oga"});
            if (probe.has(28, "\x7f" "FLAC")) return sig("audio/ogg", "FLAC audio (Ogg)", "Audio", {".oga", ".ogg"});
            if (probe.has(28, "Speex")) return sig("audio/ogg", "Speex audio (Ogg)", "Audio", {".spx", ".ogg"});
            if (probe.has(28, "\x80theora")) return sig("video/ogg", "Theora video (Ogg)", "Video", {".ogv", ".ogg"});
            return sig("application/ogg", "Ogg container", "Audio", {".ogg", ".oga", ".ogv", ".ogx", ".opus", ".spx"});
        }

        std::optional<Signature> detect_elf(const Probe& probe) {
            if (!probe.has(0, "\x7F" "ELF")) {
                return std::nullopt;
            }
            const bool little = probe.at(5) == 1;
            const unsigned type = little ? (probe.at(16) | (probe.at(17) << 8)) : ((probe.at(16) << 8) | probe.at(17));
            switch (type) {
                case 1: return sig("application/x-object", "ELF relocatable object", "Executable");
                case 2: return sig("application/x-executable", "ELF executable", "Executable");
                case 3: return sig("application/x-sharedlib", "ELF shared object / PIE executable", "Executable");
                case 4: return sig("application/x-coredump", "ELF core dump", "Executable");
                default: return sig("application/x-elf", "ELF binary", "Executable");
            }
        }

        std::optional<Signature> detect_script(const Probe& probe) {
            if (!probe.has(0, "#!")) {
                return std::nullopt;
            }
            std::size_t end = 2;
            while (end < probe.size && end < 256 && probe.data[end] != '\n') {
                ++end;
            }
            std::string line(reinterpret_cast<const char*>(probe.data + 2), end - 2);
            line = trim(line);

            // "/usr/bin/env -S python3 -u" -> "python3"
            std::vector<std::string> tokens;
            std::size_t start = 0;
            while (start < line.size()) {
                std::size_t space = line.find_first_of(" \t", start);
                if (space == std::string::npos) {
                    space = line.size();
                }
                if (space > start) {
                    tokens.push_back(line.substr(start, space - start));
                }
                start = space + 1;
            }
            std::string interpreter;
            for (std::size_t i = 0; i < tokens.size(); ++i) {
                std::string name = tokens[i].substr(tokens[i].find_last_of('/') + 1);
                if (i == 0 && name == "env") {
                    continue;
                }
                if (!name.empty() && name[0] == '-') {
                    continue;
                }
                interpreter = name;
                break;
            }
            if (interpreter.empty()) {
                interpreter = "unknown";
            }

            std::string mime = "text/x-script";
            if (interpreter.rfind("python", 0) == 0) mime = "text/x-python";
            else if (interpreter == "sh" || interpreter == "bash" || interpreter == "zsh" || interpreter == "dash" ||
                     interpreter == "ksh") mime = "text/x-shellscript";
            else if (interpreter.rfind("perl", 0) == 0) mime = "text/x-perl";
            else if (interpreter.rfind("ruby", 0) == 0) mime = "text/x-ruby";
            else if (interpreter == "node" || interpreter == "nodejs" || interpreter == "deno" || interpreter == "bun") mime = "text/javascript";
            else if (interpreter.rfind("php", 0) == 0) mime = "text/x-php";

            Signature result;
            result.mime = mime;
            result.description = "Script (" + interpreter + ")";
            result.category = "Text";
            return result;
        }

        std::optional<Signature> detect(const Probe& p) {
            if (p.size == 0) {
                return std::nullopt;
            }

            // Images
            if (p.has(0, "\x89PNG\r\n\x1A\n")) return sig("image/png", "PNG image", "Image", {".png", ".apng"});
            if (p.has(0, "\xFF\xD8\xFF")) return sig("image/jpeg", "JPEG image", "Image", {".jpg", ".jpeg", ".jpe", ".jfif", ".jfi"});
            if (p.has(0, "GIF87a") || p.has(0, "GIF89a")) return sig("image/gif", "GIF image", "Image", {".gif"});
            if (p.has(0, "II*\0", 4) || p.has(0, "MM\0*", 4)) {
                return sig("image/tiff", "TIFF image", "Image",
                           {".tif", ".tiff", ".dng", ".nef", ".nrw", ".cr2", ".arw", ".srf", ".sr2", ".orf", ".pef", ".rw2", ".raf", ".3fr", ".erf", ".mos"});
            }
            if (p.has(0, "IIRO") || p.has(0, "IIU\0", 4)) return sig("image/x-raw", "Camera raw image", "Image", {".orf", ".rw2"});
            if (p.has(0, "BM") && p.size >= 18) {
                const std::uint32_t header_size = p.le32(14);
                if (header_size == 12 || header_size == 40 || header_size == 52 || header_size == 56 ||
                    header_size == 64 || header_size == 108 || header_size == 124) {
                    return sig("image/bmp", "BMP image", "Image", {".bmp", ".dib"});
                }
            }
            if (p.has(0, "\0\0\1\0", 4) && p.size >= 6 && p.at(4) > 0 && p.at(5) == 0) {
                return sig("image/vnd.microsoft.icon", "Windows icon", "Image", {".ico"});
            }
            if (p.has(0, "\0\0\2\0", 4) && p.size >= 6 && p.at(4) > 0 && p.at(5) == 0) {
                return sig("image/x-win-bitmap", "Windows cursor", "Image", {".cur"});
            }
            if (p.has(0, "8BPS")) return sig("image/vnd.adobe.photoshop", "Photoshop document", "Image", {".psd", ".psb"});
            if (p.has(0, "\xFF\x0A") || p.has(0, "\0\0\0\x0CJXL \r\n\x87\n", 12)) return sig("image/jxl", "JPEG XL image", "Image", {".jxl"});
            if (p.has(0, "\0\0\0\x0CjP  \r\n\x87\n", 12)) return sig("image/jp2", "JPEG 2000 image", "Image", {".jp2", ".j2k", ".jpx", ".jpf"});
            if (p.has(0, "\x76\x2F\x31\x01")) return sig("image/x-exr", "OpenEXR image", "Image", {".exr"});
            if (p.has(0, "#?RADIANCE") || p.has(0, "#?RGBE")) return sig("image/vnd.radiance", "Radiance HDR image", "Image", {".hdr", ".pic"});
            if (p.has(0, "qoif")) return sig("image/qoi", "QOI image", "Image", {".qoi"});
            if (p.has(0, "DDS ")) return sig("image/vnd-ms.dds", "DirectDraw surface", "Image", {".dds"});
            if (p.size >= 3 && p.at(0) == 'P' && p.at(1) >= '1' && p.at(1) <= '7' && std::isspace(p.at(2))) {
                return sig("image/x-portable-anymap", "Netpbm image", "Image", {".pbm", ".pgm", ".ppm", ".pnm", ".pam"});
            }

            if (auto bmff = detect_iso_bmff(p)) return bmff;
            if (auto riff = detect_riff(p)) return riff;

            // Audio / video containers
            if (p.has(0, "\x1A\x45\xDF\xA3")) {
                if (p.contains("webm", 64)) return sig("video/webm", "WebM video", "Video", {".webm", ".weba"});
                return sig("video/x-matroska", "Matroska video", "Video", {".mkv", ".mka", ".mks", ".mk3d", ".webm"});
            }
            if (p.has(0, "FLV\x01")) return sig("video/x-flv", "Flash video", "Video", {".flv"});
            if (p.has(0, "\x30\x26\xB2\x75\x8E\x66\xCF\x11")) return sig("video/x-ms-asf", "ASF/WMV/WMA media", "Video", {".wmv", ".wma", ".asf"});
            if (p.has(0, "\0\0\x01\xBA", 4)) return sig("video/mpeg", "MPEG program stream", "Video", {".mpg", ".mpeg", ".vob", ".m2p"});
            if (p.has(0, "\0\0\x01\xB3", 4)) return sig("video/mpeg", "MPEG video stream", "Video", {".mpg", ".mpeg", ".m1v", ".m2v"});
            if (p.size > 376 && p.at(0) == 0x47 && p.at(188) == 0x47 && p.at(376) == 0x47) {
                return sig("video/mp2t", "MPEG transport stream", "Video", {".ts", ".mts", ".m2ts", ".tsv"});
            }
            if (p.size > 384 && p.at(4) == 0x47 && p.at(196) == 0x47 && p.at(388) == 0x47) {
                return sig("video/mp2t", "MPEG-2 transport stream (BDAV)", "Video", {".m2ts", ".mts"});
            }
            if (p.has(0, "fLaC")) return sig("audio/flac", "FLAC audio", "Audio", {".flac"});
            if (p.has(0, "OggS")) return detect_ogg(p);
            if (p.has(0, "MThd")) return sig("audio/midi", "MIDI audio", "Audio", {".mid", ".midi", ".kar", ".rmi"});
            if (p.has(0, "FORM") && (p.has(8, "AIFF") || p.has(8, "AIFC"))) return sig("audio/aiff", "AIFF audio", "Audio", {".aif", ".aiff", ".aifc"});
            if (p.has(0, "#!AMR")) return sig("audio/amr", "AMR audio", "Audio", {".amr"});
            if (p.has(0, "wvpk")) return sig("audio/x-wavpack", "WavPack audio", "Audio", {".wv"});
            if (p.has(0, "MAC ")) return sig("audio/x-ape", "Monkey's Audio", "Audio", {".ape"});
            if (p.has(0, "caff")) return sig("audio/x-caf", "Core Audio format", "Audio", {".caf"});
            if (p.has(0, ".snd")) return sig("audio/basic", "Sun/NeXT audio", "Audio", {".au", ".snd"});
            if (p.has(0, "ID3")) return sig("audio/mpeg", "MP3 audio (ID3 tagged)", "Audio", {".mp3", ".mp2", ".aac", ".flac", ".m4a"});
            if (p.size >= 2 && p.at(0) == 0xFF && (p.at(1) & 0xF6) == 0xF0) {
                return sig("audio/aac", "AAC audio (ADTS)", "Audio", {".aac", ".adts"});
            }
            if (p.size >= 4 && p.at(0) == 0xFF && (p.at(1) & 0xE0) == 0xE0 && ((p.at(1) >> 1) & 0x03) != 0 &&
                ((p.at(1) >> 3) & 0x03) != 1 && (p.at(2) & 0xF0) != 0xF0 && (p.at(2) & 0x0C) != 0x0C) {
                return sig("audio/mpeg", "MPEG audio (MP3)", "Audio", {".mp3", ".mp2", ".mpga"});
            }

            // Documents
            if (p.has(0, "%PDF-")) return sig("application/pdf", "PDF document", "Document", {".pdf", ".ai"});
            if (p.has(0, "%!PS")) return sig("application/postscript", "PostScript document", "Document", {".ps", ".eps", ".ai"});
            if (p.has(0, "\xC5\xD0\xD3\xC6")) return sig("application/postscript", "Encapsulated PostScript (binary)", "Document", {".eps"});
            if (p.has(0, "{\\rtf")) return sig("application/rtf", "Rich Text Format document", "Document", {".rtf", ".doc"});
            if (p.has(0, "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1")) {
                return sig("application/x-ole-storage", "Microsoft OLE2 compound document", "Document",
                           {".doc", ".dot", ".xls", ".xlt", ".ppt", ".pps", ".pot", ".msi", ".msg", ".vsd", ".pub", ".mpp", ".db"});
            }
            if (p.has(0, "AT&TFORM") && p.has(12, "DJV")) return sig("image/vnd.djvu", "DjVu document", "Document", {".djvu", ".djv"});
            if (p.has(0, "BOOKMOBI", 8) || p.has(60, "BOOKMOBI")) return sig("application/x-mobipocket-ebook", "Mobipocket e-book", "Document", {".mobi", ".azw", ".azw3", ".prc"});

            // Archives and compression
            if (p.has(0, "PK\x03\x04") || p.has(0, "PK\x05\x06") || p.has(0, "PK\x07\x08")) return detect_zip(p);
            if (p.has(0, "Rar!\x1A\x07")) return sig("application/vnd.rar", "RAR archive", "Archive", {".rar", ".cbr"});
            if (p.has(0, "7z\xBC\xAF\x27\x1C")) return sig("application/x-7z-compressed", "7-Zip archive", "Archive", {".7z", ".cb7"});
            if (p.has(0, "\x1F\x8B")) return sig("application/gzip", "gzip compressed data", "Archive", {".gz", ".tgz", ".svgz", ".emz", ".gzip", ".z"});
            if (p.has(0, "BZh") && p.at(3) >= '1' && p.at(3) <= '9') return sig("application/x-bzip2", "bzip2 compressed data", "Archive", {".bz2", ".tbz", ".tbz2", ".tb2"});
            if (p.has(0, "\xFD" "7zXZ\0", 6)) return sig("application/x-xz", "XZ compressed data", "Archive", {".xz", ".txz"});
            if (p.has(0, "\x28\xB5\x2F\xFD")) return sig("application/zstd", "Zstandard compressed data", "Archive", {".zst", ".tzst", ".zstd"});
            if (p.has(0, "\x04\x22\x4D\x18")) return sig("application/x-lz4", "LZ4 compressed data", "Archive", {".lz4", ".tlz4"});
            if (p.has(0, "LZIP")) return sig("application/x-lzip", "lzip compressed data", "Archive", {".lz", ".tlz"});
            if (p.has(0, "\x1F\x9D")) return sig("application/x-compress", "Unix compress data", "Archive", {".z", ".taz"});
            if (p.has(0, "MSCF")) return sig("application/vnd.ms-cab-compressed", "Microsoft Cabinet archive", "Archive", {".cab"});
            if (p.has(0, "!<arch>\ndebian")) return sig("application/vnd.debian.binary-package", "Debian package", "Archive", {".deb", ".udeb"});
            if (p.has(0, "!<arch>\n")) return sig("application/x-archive", "ar archive (static library)", "Archive", {".a", ".lib", ".ar"});
            if (p.has(0, "\xED\xAB\xEE\xDB")) return sig("application/x-rpm", "RPM package", "Archive", {".rpm"});
            if (p.has(0, "070701") || p.has(0, "070702") || p.has(0, "070707")) return sig("application/x-cpio", "cpio archive", "Archive", {".cpio"});
            if (p.has(257, "ustar")) return sig("application/x-tar", "tar archive", "Archive", {".tar"});
            if (p.has(0, "hsqs") || p.has(0, "sqsh")) return sig("application/vnd.squashfs", "SquashFS filesystem", "Disk Image", {".squashfs", ".sqfs", ".snap", ".sfs"});
            if (p.has(0x8001, "CD001")) return sig("application/x-iso9660-image", "ISO 9660 disc image", "Disk Image", {".iso", ".img", ".udf"});
            if (p.has(0, "QFI\xFB")) return sig("application/x-qemu-disk", "QEMU QCOW disk image", "Disk Image", {".qcow2", ".qcow", ".img"});
            if (p.has(0, "KDMV")) return sig("application/x-vmdk", "VMware disk image", "Disk Image", {".vmdk"});
            if (p.has(0, "conectix")) return sig("application/x-vhd", "Virtual PC disk image", "Disk Image", {".vhd"});
            if (p.has(0, "vhdxfile")) return sig("application/x-vhdx", "Hyper-V disk image", "Disk Image", {".vhdx"});
            if (p.has(64, "<<< Oracle VM VirtualBox Disk Image >>>")) return sig("application/x-virtualbox-vdi", "VirtualBox disk image", "Disk Image", {".vdi"});
            if (p.has(0x1FE, "\x55\xAA") && p.has(0x52, "FAT32")) return sig("application/x-raw-disk-image", "FAT32 filesystem image", "Disk Image");

            // Executables
            if (auto elf = detect_elf(p)) return elf;
            if (p.has(0, "MZ") && p.size >= 64) {
                const std::uint32_t pe_offset = p.le32(60);
                if (pe_offset + 4 <= p.size && p.has(pe_offset, "PE\0\0", 4)) {
                    return sig("application/vnd.microsoft.portable-executable", "Windows PE executable", "Executable",
                               {".exe", ".dll", ".sys", ".efi", ".scr", ".ocx", ".cpl", ".drv", ".mui", ".com", ".msstyles", ".node", ".pyd"});
                }
                return sig("application/x-dosexec", "DOS executable", "Executable", {".exe", ".com"});
            }
            if (p.has(0, "\xFE\xED\xFA\xCE") || p.has(0, "\xFE\xED\xFA\xCF") || p.has(0, "\xCE\xFA\xED\xFE") || p.has(0, "\xCF\xFA\xED\xFE")) {
                return sig("application/x-mach-binary", "Mach-O binary", "Executable");
            }
            if (p.has(0, "\xCA\xFE\xBA\xBE")) {
                // Universal Mach-O stores a small architecture count here; Java classes store a version >= 45.
                if (p.be32(4) < 30) return sig("application/x-mach-binary", "Mach-O universal binary", "Executable");
                return sig("application/java-vm", "Java class file", "Executable", {".class"});
            }
            if (p.has(0, "\0asm", 4)) return sig("application/wasm", "WebAssembly binary", "Executable", {".wasm"});
            if (p.has(0, "dex\n")) return sig("application/vnd.android.dex", "Android Dalvik executable", "Executable", {".dex"});
            if (p.has(0, "\x4C\0\0\0\x01\x14\x02\0", 8)) return sig("application/x-ms-shortcut", "Windows shortcut", "Binary", {".lnk"});

            // Fonts
            if (p.has(0, "wOFF")) return sig("font/woff", "WOFF font", "Font", {".woff"});
            if (p.has(0, "wOF2")) return sig("font/woff2", "WOFF2 font", "Font", {".woff2"});
            if (p.has(0, "OTTO")) return sig("font/otf", "OpenType font", "Font", {".otf"});
            if (p.has(0, "\0\x01\0\0\0", 5)) return sig("font/ttf", "TrueType font", "Font", {".ttf", ".tte", ".dfont"});
            if (p.has(0, "ttcf")) return sig("font/collection", "TrueType font collection", "Font", {".ttc"});

            // Data
            if (p.has(0, "SQLite format 3\0", 16)) return sig("application/vnd.sqlite3", "SQLite 3 database", "Database",
                                                              {".sqlite", ".sqlite3", ".db", ".db3", ".s3db", ".sl3", ".gpkg", ".mbtiles"});
            if (p.has(0, "\xD4\xC3\xB2\xA1") || p.has(0, "\xA1\xB2\xC3\xD4") || p.has(0, "\x4D\x3C\xB2\xA1") || p.has(0, "\xA1\xB2\x3C\x4D")) {
                return sig("application/vnd.tcpdump.pcap", "pcap packet capture", "Binary", {".pcap", ".cap", ".dmp"});
            }
            if (p.has(0, "\x0A\x0D\x0D\x0A")) return sig("application/x-pcapng", "pcapng packet capture", "Binary", {".pcapng", ".pcap", ".ntar"});
            if (p.has(0, "d8:announce") || p.has(0, "d13:announce-list")) return sig("application/x-bittorrent", "BitTorrent metainfo", "Binary", {".torrent"});
            if (p.has(0, "PAR1")) return sig("application/vnd.apache.parquet", "Apache Parquet data", "Database", {".parquet"});
            if (p.has(0, "\x89HDF\r\n\x1A\n")) return sig("application/x-hdf5", "HDF5 data", "Database", {".h5", ".hdf5", ".he5", ".nc"});
            if (p.has(0, "\x93NUMPY")) return sig("application/x-npy", "NumPy array", "Database", {".npy"});
            if (p.has(0, "glTF")) return sig("model/gltf-binary", "glTF binary 3D model", "Binary", {".glb"});
            if (p.has(0, "gimp xcf")) return sig("image/x-xcf", "GIMP image", "Image", {".xcf"});
            if (p.has(0, "-----BEGIN PGP")) return sig("application/pgp-keys", "OpenPGP armored data", "Text", {".asc", ".gpg", ".pgp", ".key", ".sig"});
            if (p.has(0, "-----BEGIN OPENSSH PRIVATE KEY-----")) return sig("application/x-openssh-key", "OpenSSH private key", "Text");
            if (p.has(0, "-----BEGIN ")) {
                std::size_t end = 11;
                while (end < p.size && end < 80 && p.data[end] != '-') {
                    ++end;
                }
                const std::string label(reinterpret_cast<const char*>(p.data + 11), end - 11);
                Signature pem;
                pem.mime = "application/x-pem-file";
                pem.description = "PEM " + to_lowercase(label);
                pem.category = "Text";
                return pem;
            }
            if (p.has(0, "ssh-rsa ") || p.has(0, "ssh-ed25519 ") || p.has(0, "ecdsa-sha2-")) {
                return sig("text/plain", "OpenSSH public key", "Text", {".pub"});
            }

            // Markup and scripts
            if (auto script = detect_script(p)) return script;
            if (p.starts_with_text("<?xml")) {
                if (p.contains("<svg", 4096)) return sig("image/svg+xml", "SVG image", "Image", {".svg", ".svgz"});
                if (p.contains("<plist", 4096)) return sig("application/x-plist", "Property list (XML)", "Text", {".plist", ".xml"});
                return sig("application/xml", "XML document", "Text");
            }
            if (p.starts_with_text("<svg")) return sig("image/svg+xml", "SVG image", "Image", {".svg"});
            if (p.starts_with_text("<!doctype html") || p.starts_with_text("<html")) {
                return sig("text/html", "HTML document", "Text", {".html", ".htm", ".xhtml", ".shtml", ".php", ".tpl", ".twig", ".hbs", ".jsp", ".vue", ".svelte", ".erb"});
            }
            if (p.has(0, "bplist00")) return sig("application/x-bplist", "Property list (binary)", "Binary", {".plist"});
            return std::nullopt;
        }

        const std::unordered_map<std::string, ExtensionInfo>& extension_table() {
            static const std::unordered_map<std::string, ExtensionInfo> table = [] {
                std::unordered_map<std::string, ExtensionInfo> map;
                auto add = [&](const std::string& category, std::initializer_list<std::pair<const char*, const char*>> items) {
                    for (const auto& item : items) {
                        map[item.first] = ExtensionInfo {category, item.second};
                    }
                };
                add("Image", {{".jpg", "image/jpeg"}, {".jpeg", "image/jpeg"}, {".png", "image/png"}, {".gif", "image/gif"},
                              {".bmp", "image/bmp"}, {".tif", "image/tiff"}, {".tiff", "image/tiff"}, {".webp", "image/webp"},
                              {".svg", "image/svg+xml"}, {".ico", "image/vnd.microsoft.icon"}, {".heic", "image/heic"},
                              {".heif", "image/heif"}, {".avif", "image/avif"}, {".jxl", "image/jxl"}, {".psd", "image/vnd.adobe.photoshop"},
                              {".tga", "image/x-tga"}, {".dng", "image/x-adobe-dng"}, {".cr2", "image/x-canon-cr2"},
                              {".cr3", "image/x-canon-cr3"}, {".nef", "image/x-nikon-nef"}, {".arw", "image/x-sony-arw"},
                              {".raf", "image/x-fuji-raf"}, {".hdr", "image/vnd.radiance"}, {".exr", "image/x-exr"},
                              {".qoi", "image/qoi"}, {".xcf", "image/x-xcf"}, {".ppm", "image/x-portable-pixmap"},
                              {".pgm", "image/x-portable-graymap"}, {".pbm", "image/x-portable-bitmap"}});
                add("Video", {{".mp4", "video/mp4"}, {".m4v", "video/mp4"}, {".mkv", "video/x-matroska"}, {".webm", "video/webm"},
                              {".avi", "video/x-msvideo"}, {".mov", "video/quicktime"}, {".flv", "video/x-flv"},
                              {".wmv", "video/x-ms-wmv"}, {".mpg", "video/mpeg"}, {".mpeg", "video/mpeg"},
                              {".mts", "video/mp2t"}, {".m2ts", "video/mp2t"}, {".3gp", "video/3gpp"}, {".ogv", "video/ogg"},
                              {".vob", "video/mpeg"}, {".f4v", "video/x-f4v"}});
                add("Audio", {{".mp3", "audio/mpeg"}, {".wav", "audio/wav"}, {".flac", "audio/flac"}, {".aac", "audio/aac"},
                              {".ogg", "audio/ogg"}, {".oga", "audio/ogg"}, {".opus", "audio/opus"}, {".m4a", "audio/mp4"},
                              {".m4b", "audio/mp4"}, {".wma", "audio/x-ms-wma"}, {".aiff", "audio/aiff"}, {".aif", "audio/aiff"},
                              {".mid", "audio/midi"}, {".midi", "audio/midi"}, {".amr", "audio/amr"}, {".ape", "audio/x-ape"},
                              {".wv", "audio/x-wavpack"}, {".mka", "audio/x-matroska"}, {".alac", "audio/mp4"}, {".dsf", "audio/x-dsf"}});
                add("Archive", {{".zip", "application/zip"}, {".rar", "application/vnd.rar"}, {".7z", "application/x-7z-compressed"},
                                {".tar", "application/x-tar"}, {".gz", "application/gzip"}, {".tgz", "application/gzip"},
                                {".bz2", "application/x-bzip2"}, {".xz", "application/x-xz"}, {".txz", "application/x-xz"},
                                {".zst", "application/zstd"}, {".lz4", "application/x-lz4"}, {".lz", "application/x-lzip"},
                                {".deb", "application/vnd.debian.binary-package"}, {".rpm", "application/x-rpm"},
                                {".jar", "application/java-archive"}, {".apk", "application/vnd.android.package-archive"},
                                {".cab", "application/vnd.ms-cab-compressed"}, {".cpio", "application/x-cpio"}, {".whl", "application/zip"}});
                add("Disk Image", {{".iso", "application/x-iso9660-image"}, {".img", "application/octet-stream"},
                                   {".qcow2", "application/x-qemu-disk"}, {".vmdk", "application/x-vmdk"}, {".vdi", "application/x-virtualbox-vdi"},
                                   {".vhd", "application/x-vhd"}, {".vhdx", "application/x-vhdx"}, {".dmg", "application/x-apple-diskimage"},
                                   {".squashfs", "application/vnd.squashfs"}});
                add("Document", {{".pdf", "application/pdf"}, {".doc", "application/msword"},
                                 {".docx", "application/vnd.openxmlformats-officedocument.wordprocessingml.document"},
                                 {".xls", "application/vnd.ms-excel"},
                                 {".xlsx", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"},
                                 {".ppt", "application/vnd.ms-powerpoint"},
                                 {".pptx", "application/vnd.openxmlformats-officedocument.presentationml.presentation"},
                                 {".odt", "application/vnd.oasis.opendocument.text"}, {".ods", "application/vnd.oasis.opendocument.spreadsheet"},
                                 {".odp", "application/vnd.oasis.opendocument.presentation"}, {".rtf", "application/rtf"},
                                 {".epub", "application/epub+zip"}, {".mobi", "application/x-mobipocket-ebook"},
                                 {".djvu", "image/vnd.djvu"}, {".ps", "application/postscript"}, {".eps", "application/postscript"}});
                add("Executable", {{".exe", "application/vnd.microsoft.portable-executable"}, {".dll", "application/vnd.microsoft.portable-executable"},
                                   {".so", "application/x-sharedlib"}, {".o", "application/x-object"}, {".a", "application/x-archive"},
                                   {".class", "application/java-vm"}, {".wasm", "application/wasm"}, {".dex", "application/vnd.android.dex"},
                                   {".elf", "application/x-executable"}, {".bin", "application/octet-stream"}, {".appimage", "application/x-executable"}});
                add("Font", {{".ttf", "font/ttf"}, {".otf", "font/otf"}, {".woff", "font/woff"}, {".woff2", "font/woff2"}, {".ttc", "font/collection"}});
                add("Database", {{".sqlite", "application/vnd.sqlite3"}, {".sqlite3", "application/vnd.sqlite3"}, {".db", "application/vnd.sqlite3"},
                                 {".parquet", "application/vnd.apache.parquet"}, {".h5", "application/x-hdf5"}, {".npy", "application/x-npy"}});
                add("Text", {{".txt", "text/plain"}, {".md", "text/markdown"}, {".markdown", "text/markdown"}, {".rst", "text/x-rst"},
                             {".csv", "text/csv"}, {".tsv", "text/tab-separated-values"}, {".log", "text/plain"},
                             {".json", "application/json"}, {".jsonl", "application/jsonl"}, {".ndjson", "application/x-ndjson"},
                             {".xml", "application/xml"}, {".yaml", "application/yaml"}, {".yml", "application/yaml"},
                             {".toml", "application/toml"}, {".ini", "text/plain"}, {".cfg", "text/plain"}, {".conf", "text/plain"},
                             {".env", "text/plain"}, {".html", "text/html"}, {".htm", "text/html"}, {".css", "text/css"},
                             {".scss", "text/x-scss"}, {".less", "text/x-less"}, {".js", "text/javascript"}, {".mjs", "text/javascript"},
                             {".cjs", "text/javascript"}, {".ts", "text/x-typescript"}, {".tsx", "text/tsx"}, {".jsx", "text/jsx"},
                             {".c", "text/x-c"}, {".h", "text/x-c"}, {".cpp", "text/x-c++"}, {".cc", "text/x-c++"},
                             {".cxx", "text/x-c++"}, {".hpp", "text/x-c++"}, {".hh", "text/x-c++"}, {".cs", "text/x-csharp"},
                             {".java", "text/x-java"}, {".kt", "text/x-kotlin"}, {".kts", "text/x-kotlin"}, {".go", "text/x-go"},
                             {".rs", "text/x-rust"}, {".py", "text/x-python"}, {".pyi", "text/x-python"}, {".rb", "text/x-ruby"},
                             {".php", "text/x-php"}, {".pl", "text/x-perl"}, {".pm", "text/x-perl"}, {".lua", "text/x-lua"},
                             {".swift", "text/x-swift"}, {".dart", "text/x-dart"}, {".scala", "text/x-scala"}, {".r", "text/x-r"},
                             {".sql", "application/sql"}, {".sh", "text/x-shellscript"}, {".bash", "text/x-shellscript"},
                             {".zsh", "text/x-shellscript"}, {".fish", "text/x-shellscript"}, {".ps1", "text/x-powershell"},
                             {".bat", "text/x-msdos-batch"}, {".cmd", "text/x-msdos-batch"}, {".vue", "text/x-vue"},
                             {".svelte", "text/x-svelte"}, {".tex", "text/x-tex"}, {".bib", "text/x-bibtex"},
                             {".srt", "application/x-subrip"}, {".vtt", "text/vtt"}, {".ass", "text/x-ssa"},
                             {".diff", "text/x-diff"}, {".patch", "text/x-diff"}, {".mk", "text/x-makefile"},
                             {".cmake", "text/x-cmake"}, {".gradle", "text/x-gradle"}, {".dockerfile", "text/x-dockerfile"},
                             {".proto", "text/x-protobuf"}, {".graphql", "application/graphql"}, {".gql", "application/graphql"},
                             {".tf", "text/x-terraform"}, {".nix", "text/x-nix"}, {".zig", "text/x-zig"}, {".hs", "text/x-haskell"},
                             {".ex", "text/x-elixir"}, {".exs", "text/x-elixir"}, {".erl", "text/x-erlang"}, {".clj", "text/x-clojure"},
                             {".asm", "text/x-asm"}, {".s", "text/x-asm"}, {".pem", "application/x-pem-file"},
                             {".crt", "application/x-x509-ca-cert"}, {".csr", "application/pkcs10"}, {".ics", "text/calendar"},
                             {".vcf", "text/vcard"}, {".gitignore", "text/plain"}, {".lock", "text/plain"}});
                return map;
            }();
            return table;
        }
    }

    std::optional<Signature> detect_signature(const unsigned char* data, std::size_t size) {
        return detect(Probe {data, size});
    }

    std::optional<ExtensionInfo> lookup_extension(const std::filesystem::path& path) {
        std::string extension = to_lowercase(path.extension().string());
        if (extension.empty()) {
            // Dotfiles like ".gitignore" have no extension but a meaningful name.
            const std::string name = to_lowercase(path.filename().string());
            if (!name.empty() && name[0] == '.') {
                extension = name;
            } else if (name == "makefile" || name == "dockerfile" || name == "readme" || name == "license" ||
                       name == "changelog" || name == "cmakelists.txt") {
                return ExtensionInfo {"Text", "text/plain"};
            } else {
                return std::nullopt;
            }
        }
        const auto& table = extension_table();
        const auto it = table.find(extension);
        if (it == table.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    bool extension_matches(const Signature& signature, const std::filesystem::path& path) {
        if (signature.extensions.empty()) {
            return true;
        }
        const std::string extension = to_lowercase(path.extension().string());
        if (extension.empty()) {
            return true;
        }
        return std::find(signature.extensions.begin(), signature.extensions.end(), extension) !=
               signature.extensions.end();
    }
}
