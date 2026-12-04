#include <vector>
#include <sstream>
#include "file_probe/cli.hpp"
#include "file_probe/hash.hpp"
#include "file_probe/media.hpp"
#include "file_probe/utils.hpp"

namespace file_probe
{
    void print_help(std::ostream& out, const std::string& program_name)
    {
        out << "Usage: " << program_name << " [options] <path>...\n"
            << "\n"
            << "Inspect files and directories and display detailed information:\n"
            << "  - content-based type detection (magic bytes) with MIME type and extension check\n"
            << "  - permissions, ownership, timestamps incl. creation time, inode, filesystem, xattrs\n"
            << "  - checksums (MD5, SHA-1, SHA-256) and checksum verification\n"
            << "  - text statistics: encoding, line endings, lines, words, characters\n"
            << "  - images: resolution, channels, EXIF (camera, exposure, GPS)\n"
            << "  - audio/video: container, duration, streams, codecs, tags (via FFmpeg)\n"
            << "  - archives (ZIP, tar, gzip), PDF documents and ELF binaries\n"
            << "  - directories: recursive totals, largest files, breakdown by extension\n"
            << "\n"
            << "Options:\n"
            << "  -h, --help             Show this help message and exit\n"
            << "  -V, --version          Show version information and exit\n"
            << "  -e, --extended         Show all details (checksums, content analysis, full filesystem info,\n"
            << "                         directory scan); default output is a short overview\n"
            << "  -j, --json             Emit machine-readable JSON\n"
            << "      --pretty           Indent JSON output (implies --json)\n"
            << "      --color[=WHEN]     Colorize output: auto (default), always, never\n"
            << "      --no-color         Same as --color=never (NO_COLOR is honoured too)\n"
            << "      --hash=LIST        Checksums to compute: md5,sha1,sha256,all,none\n"
            << "                         (default: sha256 with --extended, none otherwise)\n"
            << "      --no-hash          Do not compute checksums (fast for large files)\n"
            << "      --verify=HASH      Compare file checksum with HASH (MD5/SHA-1/SHA-256 by length)\n"
            << "  -n, --top=N            Number of largest files listed for directories (default: 5, 0 = off)\n"
            << "  -d, --max-depth=N      Limit directory recursion depth\n"
            << "      --no-content       Skip content analysis (text stats, media, EXIF, archives)\n"
            << "      --                 Treat all following arguments as paths\n"
            << "\n"
            << "Exit status: 0 on success, 1 if a path is missing or verification failed, 2 on usage error.\n";
    }

    void print_version(std::ostream& out)
    {
        out << "file-probe " << FILE_PROBE_VERSION << "\n"
            << "FFmpeg support: " << (media_support_available() ? "yes" : "no") << "\n";
    }

    namespace
    {
        bool parse_size(const std::string& text, std::size_t& out)
        {
            if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos || text.size() > 9)
            {
                return false;
            }
            out = static_cast<std::size_t>(std::stoul(text));
            return true;
        }

        bool parse_hash_list(const std::string& text, HashSelection& selection)
        {
            HashSelection result;
            result.sha256 = false;
            std::stringstream stream(to_lowercase(text));
            std::string item;
            bool any = false;
            while (std::getline(stream, item, ','))
            {
                item = trim(item);
                if (item.empty())
                    continue;
                any = true;
                if (item == "md5")
                    result.md5 = true;
                else if (item == "sha1" || item == "sha-1")
                    result.sha1 = true;
                else if (item == "sha256" || item == "sha-256")
                    result.sha256 = true;
                else if (item == "all")
                    result.md5 = result.sha1 = result.sha256 = true;
                else if (item == "none")
                    result.md5 = result.sha1 = result.sha256 = false;
                else
                    return false;
            }
            if (!any)
                return false;
            selection = result;
            return true;
        }
    }

    Options parse_cli(int argc, char* argv[])
    {
        Options options;
        bool literal_mode = false;

        auto fail = [&](const std::string& message)
        {
            options.valid = false;
            options.error_message = message;
            return options;
        };

        for (int index = 1; index < argc; ++index)
        {
            const std::string argument = argv[index];
            if (literal_mode || argument.empty() || argument[0] != '-' || argument == "-")
            {
                options.paths.push_back(argument);
                continue;
            }
            if (argument == "--")
            {
                literal_mode = true;
                continue;
            }

            // Split "--name=value".
            std::string name = argument;
            std::optional<std::string> inline_value;
            if (argument.rfind("--", 0) == 0)
            {
                const std::size_t equals = argument.find('=');
                if (equals != std::string::npos)
                {
                    name = argument.substr(0, equals);
                    inline_value = argument.substr(equals + 1);
                }
            }

            auto require_value = [&](std::string& out) -> bool
            {
                if (inline_value)
                {
                    out = *inline_value;
                    return true;
                }
                if (index + 1 < argc)
                {
                    out = argv[++index];
                    return true;
                }
                return false;
            };

            auto no_value = [&]()
            {
                return !inline_value.has_value();
            };

            if ((name == "-h" || name == "--help" || name == "-help") && no_value())
            {
                options.show_help = true;
            }
            else if ((name == "-V" || name == "--version") && no_value())
            {
                options.show_version = true;
            }
            else if ((name == "-j" || name == "--json") && no_value())
            {
                options.json_output = true;
            }
            else if (name == "--pretty" && no_value())
            {
                options.json_output = true;
                options.json_pretty = true;
            }
            else if (name == "--no-color" && no_value())
            {
                options.color = ColorMode::Never;
            }
            else if (name == "--color" || name == "--colour")
            {
                const std::string value = inline_value.value_or("always");
                if (value == "auto") options.color = ColorMode::Auto;
                else if (value == "always" || value == "yes") options.color = ColorMode::Always;
                else if (value == "never" || value == "no") options.color = ColorMode::Never;
                else return fail("Invalid value for --color: " + value + " (expected auto, always or never)");
            }
            else if ((name == "-e" || name == "--extended" || name == "--extend") && no_value())
            {
                options.extended = true;
            }
            else if (name == "--no-hash" && no_value())
            {
                options.hashes = HashSelection {false, false, false};
                options.hash_explicit = true;
            }
            else if (name == "--hash")
            {
                std::string value;
                if (!require_value(value))
                    return fail("Option --hash requires a value.");
                if (!parse_hash_list(value, options.hashes))
                {
                    return fail("Invalid value for --hash: " + value + " (expected md5, sha1, sha256, all or none)");
                }
                options.hash_explicit = true;
            }
            else if (name == "--verify")
            {
                std::string value;
                if (!require_value(value))
                    return fail("Option --verify requires a checksum.");
                value = trim(value);
                if (!algorithm_for_digest(value))
                {
                    return fail("Invalid checksum for --verify: expected 32 (MD5), 40 (SHA-1) or 64 (SHA-256) hex characters.");
                }
                options.verify = to_lowercase(value);
            }
            else if (name == "-n" || name == "--top")
            {
                std::string value;
                if (!require_value(value) || !parse_size(value, options.top_count))
                {
                    return fail("Option " + name + " requires a non-negative number.");
                }
            }
            else if (name == "-d" || name == "--max-depth")
            {
                std::string value;
                std::size_t depth = 0;
                if (!require_value(value) || !parse_size(value, depth) || depth == 0)
                {
                    return fail("Option " + name + " requires a positive number.");
                }
                options.max_depth = depth;
            }
            else if (name == "--no-content" && no_value())
            {
                options.content_analysis = false;
            }
            else
            {
                return fail("Unknown option: " + argument);
            }
        }

        if (!options.show_help && !options.show_version && options.paths.empty())
        {
            return fail("Missing path argument.");
        }
        return options;
    }
}
