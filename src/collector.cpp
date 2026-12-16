#include <grp.h>
#include <pwd.h>
#include <fcntl.h>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <sys/sysmacros.h>
#include "file_probe/hash.hpp"
#include "file_probe/text.hpp"
#include "file_probe/image.hpp"
#include "file_probe/magic.hpp"
#include "file_probe/media.hpp"
#include "file_probe/utils.hpp"
#include "file_probe/formats.hpp"
#include "file_probe/collector.hpp"
#include "file_probe/directory.hpp"

namespace file_probe
{
    namespace
    {
        using Path = std::filesystem::path;

        struct Timestamp
        {
            std::time_t seconds = 0;
            long nanoseconds = 0;
        };

        struct StatData
        {
            mode_t mode = 0;
            uid_t uid = 0;
            gid_t gid = 0;
            std::uint64_t size = 0;
            std::uint64_t blocks = 0;
            std::uint64_t block_size = 0;
            std::uint64_t inode = 0;
            std::uint64_t links = 0;
            dev_t device = 0;
            dev_t rdev = 0;
            Timestamp accessed, modified, changed;
            std::optional<Timestamp> born;
            std::optional<std::uint64_t> mount_id;
            std::uint64_t attributes = 0;
            std::uint64_t attributes_mask = 0;
        };

        std::optional<StatData> read_stat(const Path& path, bool follow, std::string& error)
        {
            StatData data;
#if defined(STATX_BASIC_STATS) && defined(__linux__)
            struct statx sx {};
            unsigned mask = STATX_BASIC_STATS | STATX_BTIME;
#ifdef STATX_MNT_ID
            mask |= STATX_MNT_ID;
#endif
            const int flags = follow ? 0 : AT_SYMLINK_NOFOLLOW;
            if (statx(AT_FDCWD, path.c_str(), flags, mask, &sx) == 0)
            {
                data.mode = sx.stx_mode;
                data.uid = sx.stx_uid;
                data.gid = sx.stx_gid;
                data.size = sx.stx_size;
                data.blocks = sx.stx_blocks;
                data.block_size = sx.stx_blksize;
                data.inode = sx.stx_ino;
                data.links = sx.stx_nlink;
                data.device = makedev(sx.stx_dev_major, sx.stx_dev_minor);
                data.rdev = makedev(sx.stx_rdev_major, sx.stx_rdev_minor);
                data.accessed = {static_cast<std::time_t>(sx.stx_atime.tv_sec), static_cast<long>(sx.stx_atime.tv_nsec)};
                data.modified = {static_cast<std::time_t>(sx.stx_mtime.tv_sec), static_cast<long>(sx.stx_mtime.tv_nsec)};
                data.changed = {static_cast<std::time_t>(sx.stx_ctime.tv_sec), static_cast<long>(sx.stx_ctime.tv_nsec)};
                if (sx.stx_mask & STATX_BTIME)
                {
                    data.born = Timestamp {static_cast<std::time_t>(sx.stx_btime.tv_sec), static_cast<long>(sx.stx_btime.tv_nsec)};
                }
#ifdef STATX_MNT_ID
                if (sx.stx_mask & STATX_MNT_ID)
                {
                    data.mount_id = sx.stx_mnt_id;
                }
#endif
                data.attributes = sx.stx_attributes;
                data.attributes_mask = sx.stx_attributes_mask;
                return data;
            }
            if (errno != ENOSYS)
            {
                error = std::strerror(errno);
                return std::nullopt;
            }
#endif
            struct stat st {};
            const int rc = follow ? ::stat(path.c_str(), &st) : ::lstat(path.c_str(), &st);
            if (rc != 0)
            {
                error = std::strerror(errno);
                return std::nullopt;
            }
            data.mode = st.st_mode;
            data.uid = st.st_uid;
            data.gid = st.st_gid;
            data.size = static_cast<std::uint64_t>(st.st_size);
            data.blocks = static_cast<std::uint64_t>(st.st_blocks);
            data.block_size = static_cast<std::uint64_t>(st.st_blksize);
            data.inode = st.st_ino;
            data.links = st.st_nlink;
            data.device = st.st_dev;
            data.rdev = st.st_rdev;
            data.accessed = {st.st_atim.tv_sec, st.st_atim.tv_nsec};
            data.modified = {st.st_mtim.tv_sec, st.st_mtim.tv_nsec};
            data.changed = {st.st_ctim.tv_sec, st.st_ctim.tv_nsec};
            return data;
        }

        std::string type_from_mode(mode_t mode)
        {
            if (S_ISREG(mode)) return "Regular File";
            if (S_ISDIR(mode)) return "Directory";
            if (S_ISLNK(mode)) return "Symlink";
            if (S_ISFIFO(mode)) return "Named Pipe (FIFO)";
            if (S_ISSOCK(mode)) return "Socket";
            if (S_ISBLK(mode)) return "Block Device";
            if (S_ISCHR(mode)) return "Character Device";
            return "Unknown";
        }

        std::optional<std::string> user_name(uid_t uid)
        {
            if (struct passwd* pwd = getpwuid(uid); pwd && pwd->pw_name)
            {
                return std::string(pwd->pw_name);
            }
            return std::nullopt;
        }

        std::optional<std::string> group_name(gid_t gid)
        {
            if (struct group* grp = getgrgid(gid); grp && grp->gr_name)
            {
                return std::string(grp->gr_name);
            }
            return std::nullopt;
        }

        void add_identity(Section& section, const std::string& key, const std::string& label, const std::optional<std::string>& name, unsigned id, const std::string& id_key)
        {
            const std::string id_text = std::to_string(id);
            section.add_raw(key, label, name ? *name + " (" + id_text + ")" : id_text + " (unknown)", name ? json_string(*name) : "null");
            section.add_json_only(id_key, id_text);
        }

        struct MountInfo
        {
            std::string mount_point;
            std::string fs_type;
            std::string source;
            std::string options;
        };

        std::string unescape_mountinfo(const std::string& value)
        {
            std::string out;
            for (std::size_t i = 0; i < value.size(); ++i)
            {
                if (value[i] == '\\' && i + 3 < value.size() && std::isdigit(static_cast<unsigned char>(value[i + 1])))
                {
                    out += static_cast<char>(std::stoi(value.substr(i + 1, 3), nullptr, 8));
                    i += 3;
                }
                else
                {
                    out += value[i];
                }
            }
            return out;
        }

        std::optional<MountInfo> find_mount(const std::optional<std::uint64_t>& mount_id, dev_t device, const Path& path)
        {
            std::ifstream file("/proc/self/mountinfo");
            const std::string device_text = std::to_string(major(device)) + ":" + std::to_string(minor(device));
            std::error_code ec;
            std::filesystem::path resolved = std::filesystem::canonical(path, ec);
            if (ec)
            {
                resolved = std::filesystem::absolute(path, ec).lexically_normal();
            }
            const std::string absolute = resolved.string();

            std::optional<MountInfo> best;
            std::size_t best_length = 0;
            bool best_device_match = false;
            std::string line;
            while (std::getline(file, line))
            {
                std::istringstream fields(line);
                std::uint64_t id = 0;
                std::string parent, devno, root, mount_point, options;
                if (!(fields >> id >> parent >> devno >> root >> mount_point >> options))
                {
                    continue;
                }
                const std::size_t separator = line.find(" - ");
                if (separator == std::string::npos)
                {
                    continue;
                }
                MountInfo info;
                std::istringstream tail(line.substr(separator + 3));
                tail >> info.fs_type >> info.source;
                info.mount_point = unescape_mountinfo(mount_point);
                info.source = unescape_mountinfo(info.source);
                info.options = options;

                if (mount_id)
                {
                    if (id == *mount_id)
                    {
                        return info;
                    }
                    continue;
                }
                const std::string& mp = info.mount_point;
                const bool prefix = mp == "/" || absolute == mp || (absolute.size() > mp.size() && absolute.compare(0, mp.size(), mp) == 0 && absolute[mp.size()] == '/');
                if (!prefix)
                {
                    continue;
                }
                const bool device_match = devno == device_text;
                if (!best || mp.size() > best_length || (mp.size() == best_length && (device_match || !best_device_match)))
                {
                    best_length = mp.size();
                    best_device_match = device_match;
                    best = info;
                }
            }
            return best;
        }

        std::vector<std::string> list_xattrs(const Path& path)
        {
            std::vector<std::string> names;
            const ssize_t size = listxattr(path.c_str(), nullptr, 0);
            if (size <= 0)
            {
                return names;
            }
            std::vector<char> buffer(static_cast<std::size_t>(size));
            const ssize_t got = listxattr(path.c_str(), buffer.data(), buffer.size());
            if (got <= 0)
            {
                return names;
            }
            std::size_t start = 0;
            for (std::size_t i = 0; i < static_cast<std::size_t>(got); ++i)
            {
                if (buffer[i] == '\0')
                {
                    if (i > start)
                    {
                        names.emplace_back(buffer.data() + start, i - start);
                    }
                    start = i + 1;
                }
            }
            return names;
        }

        std::vector<std::string> attribute_names([[maybe_unused]] const StatData& st)
        {
            std::vector<std::string> names;
#ifdef STATX_ATTR_IMMUTABLE
            if (st.attributes & STATX_ATTR_IMMUTABLE) names.push_back("immutable");
#endif
#ifdef STATX_ATTR_APPEND
            if (st.attributes & STATX_ATTR_APPEND) names.push_back("append-only");
#endif
#ifdef STATX_ATTR_COMPRESSED
            if (st.attributes & STATX_ATTR_COMPRESSED) names.push_back("compressed");
#endif
#ifdef STATX_ATTR_ENCRYPTED
            if (st.attributes & STATX_ATTR_ENCRYPTED) names.push_back("encrypted");
#endif
#ifdef STATX_ATTR_NODUMP
            if (st.attributes & STATX_ATTR_NODUMP) names.push_back("nodump");
#endif
#ifdef STATX_ATTR_VERITY
            if (st.attributes & STATX_ATTR_VERITY) names.push_back("fs-verity");
#endif
#ifdef STATX_ATTR_DAX
            if (st.attributes & STATX_ATTR_DAX) names.push_back("dax");
#endif
#ifdef STATX_ATTR_MOUNT_ROOT
            if (st.attributes & STATX_ATTR_MOUNT_ROOT) names.push_back("mount-root");
#endif
            return names;
        }

        void add_time(Section& section, const std::string& key, const std::string& label, const Timestamp& ts, std::time_t now)
        {
            section.add_raw(key, label, format_time(ts.seconds) + "  (" + format_relative_time(ts.seconds, now) + ")", json_string(format_time_iso(ts.seconds, ts.nanoseconds)));
        }

        Section filesystem_section(const Path& path, const StatData& st, std::vector<std::string>& warnings)
        {
            Section section("filesystem", "Filesystem");
            const std::time_t now = std::time(nullptr);

            std::string permissions = format_permissions(st.mode) + "  (" + format_mode_octal(st.mode) + ")";
            std::vector<std::string> special;
            if (st.mode & S_ISUID) special.push_back("setuid");
            if (st.mode & S_ISGID) special.push_back("setgid");
            if (st.mode & S_ISVTX) special.push_back("sticky");
            if (!special.empty())
            {
                permissions += "  [" + join(special, ", ") + "]";
            }
            section.add_raw("permissions", "Permissions", permissions, json_string(format_permissions(st.mode)));
            section.add_json_only("mode", json_string(format_mode_octal(st.mode)));
            section.add_json_only("specialBits", [&]
            {
                std::string json = "[";
                for (std::size_t i = 0; i < special.size(); ++i) json += (i ? "," : "") + json_string(special[i]);
                return json + "]";
            }());

            add_identity(section, "owner", "Owner", user_name(st.uid), st.uid, "uid");
            add_identity(section, "group", "Group", group_name(st.gid), st.gid, "gid");

            std::vector<std::string> access_rights;
            if (::access(path.c_str(), R_OK) == 0) access_rights.push_back("read");
            if (::access(path.c_str(), W_OK) == 0) access_rights.push_back("write");
            if (::access(path.c_str(), X_OK) == 0) access_rights.push_back(S_ISDIR(st.mode) ? "enter" : "execute");
            section.add_list("currentUserAccess", "Your Access", access_rights);

            add_time(section, "modified", "Modified", st.modified, now);
            add_time(section, "accessed", "Accessed", st.accessed, now);
            add_time(section, "changed", "Changed", st.changed, now);
            if (st.born)
            {
                add_time(section, "created", "Created", *st.born, now);
            }

            section.add_uint("inode", "Inode", st.inode);
            section.add_uint("hardLinks", "Hard Links", st.links);
            section.add_string("device", "Device", std::to_string(major(st.device)) + ":" + std::to_string(minor(st.device)));
            if (S_ISBLK(st.mode) || S_ISCHR(st.mode))
            {
                section.add_string("deviceNumber", "Device Number", std::to_string(major(st.rdev)) + ":" + std::to_string(minor(st.rdev)));
            }
            if (S_ISREG(st.mode))
            {
                const std::uint64_t allocated = st.blocks * 512;
                section.add_uint("allocatedBytes", "Allocated on Disk", allocated, format_size_detailed(allocated));
                if (st.size > 0 && allocated + st.block_size < st.size)
                {
                    section.add_bool("sparse", "Sparse File", true);
                }
            }
            {
                if (auto mount = find_mount(st.mount_id, st.device, path))
                {
                    section.add_raw("mount", "Filesystem", mount->fs_type + " on " + mount->mount_point + "  (" + mount->source + ")", "{\"type\":" + json_string(mount->fs_type) + ",\"mountPoint\":" + json_string(mount->mount_point) + ",\"source\":" + json_string(mount->source) + ",\"options\":" + json_string(mount->options) + "}");
                }
            }

            const auto attributes = attribute_names(st);
            if (!attributes.empty())
            {
                section.add_list("attributes", "Attributes", attributes);
            }

            const auto xattrs = list_xattrs(path);
            if (!xattrs.empty())
            {
                section.add_list("extendedAttributes", "Extended Attributes", xattrs);
                if (std::find(xattrs.begin(), xattrs.end(), "system.posix_acl_access") != xattrs.end() || std::find(xattrs.begin(), xattrs.end(), "system.posix_acl_default") != xattrs.end())
                {
                    section.add_bool("acl", "POSIX ACL", true);
                }
            }

            if ((st.mode & S_IWOTH) && !S_ISLNK(st.mode) && !(S_ISDIR(st.mode) && (st.mode & S_ISVTX)))
            {
                warnings.push_back("World-writable " + std::string(S_ISDIR(st.mode) ? "directory without sticky bit" : "file") + ".");
            }
            return section;
        }

        Section symlink_section(const Path& path, std::vector<std::string>& warnings)
        {
            Section section("symlink", "Symlink");
            std::error_code ec;
            const Path target = std::filesystem::read_symlink(path, ec);
            if (ec)
            {
                section.add_string("error", "Error", ec.message());
                return section;
            }
            section.add_string("target", "Target", target.string());
            std::vector<std::string> chain {path.string()};
            Path current = path;
            bool broken = false;
            for (int hop = 0; hop < 40; ++hop)
            {
                std::error_code link_ec;
                if (!std::filesystem::is_symlink(std::filesystem::symlink_status(current, link_ec)) || link_ec)
                {
                    break;
                }
                Path next = std::filesystem::read_symlink(current, link_ec);
                if (link_ec)
                {
                    broken = true;
                    break;
                }
                if (next.is_relative())
                {
                    next = current.parent_path() / next;
                }
                current = next.lexically_normal();
                chain.push_back(current.string());
                if (!std::filesystem::exists(std::filesystem::symlink_status(current, link_ec)))
                {
                    broken = true;
                    break;
                }
                if (hop == 39)
                {
                    warnings.push_back("Symlink chain is too long or contains a loop.");
                }
            }
            if (chain.size() > 2)
            {
                section.add_list("chain", "Chain", chain, " -> ");
            }

            std::error_code canonical_ec;
            const Path resolved = std::filesystem::canonical(path, canonical_ec);
            if (!canonical_ec)
            {
                section.add_string("resolved", "Resolved Path", resolved.string());
            }
            section.add_bool("broken", "Broken", broken || canonical_ec);
            return section;
        }

        Section hash_section(const Path& path, const StatData& st, const Options& options, Report& report)
        {
            Section section("checksums", "Checksums");
            HashSelection selection = options.hashes;

            std::optional<HashAlgorithm> verify_algorithm;
            if (options.verify)
            {
                verify_algorithm = algorithm_for_digest(*options.verify);
                if (verify_algorithm == HashAlgorithm::Md5) selection.md5 = true;
                if (verify_algorithm == HashAlgorithm::Sha1) selection.sha1 = true;
                if (verify_algorithm == HashAlgorithm::Sha256) selection.sha256 = true;
            }
            if (!selection.any())
            {
                return section;
            }

            ProgressLine progress(st.size > (64ULL << 20));
            const std::string total = format_size(st.size);
            auto result = compute_hashes(path, selection, [&](std::uint64_t done)
            {
                const int percent = st.size ? static_cast<int>(done * 100 / st.size) : 100;
                progress.update("Hashing " + path.filename().string() + "  " + format_size(done) + " / " + total + "  (" + std::to_string(percent) + " %)");
            });
            progress.clear();

            if (!result)
            {
                report.warnings.push_back("Unable to compute checksums: " + std::string(std::strerror(errno)));
                return section;
            }
            if (result->md5 && options.hashes.md5) section.add_string("md5", "MD5", *result->md5);
            if (result->sha1 && options.hashes.sha1) section.add_string("sha1", "SHA-1", *result->sha1);
            if (result->sha256 && options.hashes.sha256) section.add_string("sha256", "SHA-256", *result->sha256);

            if (options.verify && verify_algorithm)
            {
                const std::string expected = to_lowercase(*options.verify);
                std::string actual;
                if (*verify_algorithm == HashAlgorithm::Md5) actual = *result->md5;
                if (*verify_algorithm == HashAlgorithm::Sha1) actual = *result->sha1;
                if (*verify_algorithm == HashAlgorithm::Sha256) actual = *result->sha256;
                report.verify_ok = actual == expected;
                section.add_raw("verify", "Verify (" + algorithm_name(*verify_algorithm) + ")", *report.verify_ok ? "OK - checksum matches" : "MISMATCH - expected " + expected, std::string("{\"algorithm\":") + json_string(algorithm_name(*verify_algorithm)) + ",\"expected\":" + json_string(expected) + ",\"match\":" + (*report.verify_ok ? "true" : "false") + "}");
            }
            return section;
        }

        void add_text_section(const Path& path, const TextProbe& probe, Report& report)
        {
            auto stats = analyze_text(path, probe);
            if (!stats)
            {
                report.warnings.push_back("Unable to read text content.");
                return;
            }
            Section section("text", "Text");
            section.add_string("encoding", "Encoding", stats->encoding + (stats->has_bom ? " with BOM" : ""));
            section.add_json_only("bom", stats->has_bom ? "true" : "false");
            section.add_string("lineEndings", "Line Endings", stats->line_endings);
            section.add_uint("lines", "Lines", stats->lines, format_thousands(stats->lines));
            section.add_uint("blankLines", "Blank Lines", stats->blank_lines, format_thousands(stats->blank_lines));
            section.add_uint("words", "Words", stats->words, format_thousands(stats->words));
            section.add_uint("characters", "Characters", stats->characters, format_thousands(stats->characters));
            section.add_uint("longestLine", "Longest Line", stats->longest_line, plural(stats->longest_line, "character"));
            section.add_bool("finalNewline", "Final Newline", stats->trailing_newline);
            section.add_bool("tabs", "Contains Tabs", stats->has_tabs);
            section.add_bool("trailingWhitespace", "Trailing Whitespace", stats->has_trailing_whitespace);
            report.sections.push_back(std::move(section));
        }

        void add_image_sections(const Path& path, const std::string& mime, const Options& options, Report& report)
        {
            Section section("image", "Image");
            if (auto info = probe_image(path))
            {
                section.add_string("resolution", "Resolution", std::to_string(info->width) + "x" + std::to_string(info->height));
                section.add_json_only("width", std::to_string(info->width));
                section.add_json_only("height", std::to_string(info->height));
                const double megapixels = static_cast<double>(info->width) * info->height / 1e6;
                if (megapixels >= 0.1)
                {
                    section.add_real("megapixels", "Megapixels", megapixels, format_fixed(megapixels, 1) + " MP");
                }
                if (info->channels > 0)
                {
                    static const char* kChannelNames[] = {"", "grayscale", "grayscale + alpha", "RGB", "RGBA"};
                    section.add_int("channels", "Channels", info->channels, std::to_string(info->channels) + (info->channels <= 4 ? std::string(" (") + kChannelNames[info->channels] + ")" : ""));
                }
                if (info->high_bit_depth)
                {
                    section.add_string("bitDepth", "Bit Depth", "16 bits per channel");
                }
            }
            else if (auto media = options.content_analysis ? probe_media(path) : std::nullopt)
            {
                for (const auto& stream : media->streams)
                {
                    if (stream.width > 0 && stream.height > 0)
                    {
                        section.add_string("resolution", "Resolution", std::to_string(stream.width) + "x" + std::to_string(stream.height));
                        section.add_json_only("width", std::to_string(stream.width));
                        section.add_json_only("height", std::to_string(stream.height));
                        section.add_string("codec", "Codec", stream.codec);
                        if (stream.pixel_format) section.add_string("pixelFormat", "Pixel Format", *stream.pixel_format);
                        break;
                    }
                }
            }
            if (section.empty() && mime != "image/svg+xml")
            {
                report.warnings.push_back("Unable to read image dimensions.");
            }

            if (options.content_analysis)
            {
                if (auto exif = read_exif(path))
                {
                    section.children.push_back(exif_section(*exif));
                    if (exif->latitude)
                    {
                        report.warnings.push_back("Image contains GPS location data.");
                    }
                }
            }
            if (!section.empty())
            {
                report.sections.push_back(std::move(section));
            }
        }

        void analyze_regular_file(const Path& path, const StatData& st, const Options& options, Report& report)
        {
            const auto header = read_file_bytes(path.string(), kSignatureProbeSize);
            if (!header)
            {
                report.warnings.push_back("Unable to read file content: " + std::string(std::strerror(errno)));
            }
            const unsigned char* data = header ? header->data() : nullptr;
            const std::size_t size = header ? header->size() : 0;
            const auto signature = header ? detect_signature(data, size) : std::nullopt;
            const auto by_extension = lookup_extension(path);
            const TextProbe text = header ? probe_text(data, std::min<std::size_t>(size, 16384)) : TextProbe {};

            Section general("content", "Content");
            std::string category;
            std::string mime;
            std::string description;

            if (signature)
            {
                category = signature->category;
                mime = signature->mime;
                description = signature->description;
                if (!extension_matches(*signature, path))
                {
                    report.warnings.push_back("Extension '" + path.extension().string() + "' does not match the content (" + signature->description + ").");
                }
            }
            else if (st.size == 0)
            {
                category = "Empty";
                mime = "application/x-empty";
                description = "Empty file";
            }
            else if (text.is_text)
            {
                category = "Text";
                if (by_extension && (by_extension->category == "Text"))
                {
                    mime = by_extension->mime;
                }
                else
                {
                    mime = "text/plain";
                }
                description = "Text (" + text.encoding + ")";
                if (by_extension && by_extension->category != "Text")
                {
                    report.warnings.push_back("Extension suggests " + by_extension->category + " but the content is plain text.");
                }
            }
            else if (by_extension)
            {
                category = by_extension->category;
                mime = by_extension->mime;
                description = by_extension->category + " (identified by extension only)";
            }
            else
            {
                category = "Binary";
                mime = "application/octet-stream";
                description = "Binary data";
            }

            report.type = category;
            general.add_string("description", "Description", description);
            general.add_string("mime", "MIME Type", mime);
            general.add_uint("sizeBytes", "Size", st.size, format_size_detailed(st.size));
            report.sections.push_back(std::move(general));

            if (!options.content_analysis || !options.extended)
            {
                return;
            }

            if (category == "Image")
            {
                add_image_sections(path, mime, options, report);
                if (mime == "image/svg+xml" && text.is_text)
                {
                    add_text_section(path, text, report);
                }
            }
            else if (category == "Video" || category == "Audio")
            {
                if (!media_support_available())
                {
                    report.warnings.push_back("Built without FFmpeg - media details unavailable.");
                }
                else if (auto media = probe_media(path))
                {
                    report.sections.push_back(media_section(*media));
                }
                else
                {
                    report.warnings.push_back("Unable to read media information (unsupported or corrupted file).");
                }
            }
            else if (category == "Text" || (category == "Empty"))
            {
                if (text.is_text && st.size > 0)
                {
                    add_text_section(path, text, report);
                }
            }
            else if (mime == "application/x-tar")
            {
                if (auto section = inspect_tar(path, report.warnings)) report.sections.push_back(std::move(*section));
            }
            else if (mime == "application/gzip")
            {
                if (auto section = inspect_gzip(path, report.warnings)) report.sections.push_back(std::move(*section));
            }
            else if (header && size >= 4 && data[0] == 'P' && data[1] == 'K')
            {
                if (auto section = inspect_zip(path, report.warnings)) report.sections.push_back(std::move(*section));
            }
            else if (mime == "application/pdf")
            {
                if (auto section = inspect_pdf(path, report.warnings)) report.sections.push_back(std::move(*section));
            }
            else if (header && size >= 4 && std::memcmp(data, "\x7F" "ELF", 4) == 0)
            {
                if (auto section = inspect_elf(path, report.warnings))
                {
                    // The header alone cannot tell a PIE executable from a shared library; the ELF parser can.
                    if (const Field* kind = section->find("kind"))
                    {
                        for (auto& existing : report.sections)
                        {
                            if (existing.key != "content") continue;
                            for (auto& field : existing.fields)
                            {
                                if (field.key == "description")
                                {
                                    field.text = "ELF " + to_lowercase(kind->text);
                                    field.json = json_string(field.text);
                                }
                            }
                        }
                    }
                    report.sections.push_back(std::move(*section));
                }
            }
        }
    }

    Report collect_report(const Path& path, const Options& options)
    {
        Report report;
        report.input_path = path;
        std::error_code absolute_error;
        report.absolute_path = std::filesystem::absolute(path, absolute_error).lexically_normal();
        if (absolute_error)
        {
            report.absolute_path = path;
        }

        std::string error;
        const auto link_stat = read_stat(path, false, error);
        if (!link_stat)
        {
            report.error = error.empty() ? "No such file or directory" : error;
            return report;
        }
        report.is_symlink = S_ISLNK(link_stat->mode);

        Section overview("general", "General");
        overview.add_string("name", "Name", report.absolute_path.filename().string());
        report.sections.push_back(std::move(overview));
        std::optional<StatData> st = link_stat;
        if (report.is_symlink)
        {
            report.sections.push_back(symlink_section(path, report.warnings));
            std::string target_error;
            st = read_stat(path, true, target_error);
            if (!st)
            {
                report.exists = false;
                report.type = "Broken Symlink";
                report.sections.front().add_string("type", "Type", report.type);
                return report;
            }
        }
        report.exists = true;
        report.type = type_from_mode(st->mode);
        Section filesystem = filesystem_section(path, *st, report.warnings);

        if (S_ISREG(st->mode))
        {
            analyze_regular_file(path, *st, options, report);
            if (((options.extended || options.hash_explicit) && options.hashes.any()) || options.verify)
            {
                Section hashes = hash_section(path, *st, options, report);
                if (!hashes.empty())
                {
                    report.sections.push_back(std::move(hashes));
                }
            }
        }
        else if (S_ISDIR(st->mode))
        {
            report.sections.push_back(directory_section(path, options, report.warnings));
            if (options.verify)
            {
                report.warnings.push_back("--verify ignored: not a regular file.");
            }
        }
        else if (options.verify)
        {
            report.warnings.push_back("--verify ignored: not a regular file.");
        }

        auto& general = report.sections.front();
        general.fields.insert(general.fields.begin() + 1, Field {"type", "Type", report.type, json_string(report.type), true});
        if (!options.extended)
        {
            static const char* kBasicFilesystemKeys[] = {"permissions", "mode", "specialBits", "currentUserAccess", "created", "modified", "allocatedBytes"};
            auto& fields = filesystem.fields;
            fields.erase(std::remove_if(fields.begin(), fields.end(), [](const Field& field)
            {
                return std::none_of(std::begin(kBasicFilesystemKeys), std::end(kBasicFilesystemKeys), [&](const char* key) { return field.key == key; });
            }), fields.end());

            for (auto& section : report.sections)
            {
                if (section.key != "directory")
                {
                    continue;
                }
                static const char* kBasicDirectoryKeys[] = {"totalBytes"};
                section.children.clear();
                section.items.clear();
                section.fields.erase(std::remove_if(section.fields.begin(), section.fields.end(), [](const Field& field)
                {
                    return std::none_of(std::begin(kBasicDirectoryKeys), std::end(kBasicDirectoryKeys), [&](const char* key) { return field.key == key; });
                }), section.fields.end());
            }
        }
        report.sections.push_back(std::move(filesystem));
        return report;
    }
}
