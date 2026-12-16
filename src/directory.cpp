#include <set>
#include <queue>
#include <cerrno>
#include <cstring>
#include <algorithm>
#include <unordered_map>
#include <sys/stat.h>
#include "file_probe/utils.hpp"
#include "file_probe/directory.hpp"

namespace file_probe
{
    namespace
    {
        struct FileEntry
        {
            std::uint64_t size;
            std::string path;
            bool operator>(const FileEntry& other) const { return size > other.size; }
        };

        struct ExtensionStats
        {
            std::uint64_t count = 0;
            std::uint64_t bytes = 0;
        };
    }

    Section directory_section(const std::filesystem::path& path, const Options& options, std::vector<std::string>& warnings)
    {
        Section section("directory", "Directory");
        std::uint64_t files = 0, directories = 0, symlinks = 0, others = 0, empty_files = 0;
        std::uint64_t total_bytes = 0, allocated_bytes = 0, hardlink_duplicates = 0, unreadable = 0;
        std::uint64_t deepest = 0;
        bool depth_limited = false;
        std::vector<std::string> error_examples;
        std::set<std::pair<dev_t, ino_t>> seen_inodes;
        std::unordered_map<std::string, ExtensionStats> extensions;
        std::priority_queue<FileEntry, std::vector<FileEntry>, std::greater<FileEntry>> largest;
        std::optional<std::pair<std::time_t, std::string>> newest, oldest;
        std::error_code ec;
        std::filesystem::recursive_directory_iterator it(path, std::filesystem::directory_options::skip_permission_denied, ec);
        if (ec)
        {
            warnings.push_back("Unable to read directory: " + ec.message());
            return section;
        }

        ProgressLine progress(true);
        std::uint64_t visited = 0;
        const std::filesystem::recursive_directory_iterator end;
        while (it != end)
        {
            const auto& entry = *it;
            const std::string entry_path = entry.path().string();
            const auto depth = static_cast<std::uint64_t>(it.depth()) + 1;
            deepest = std::max(deepest, depth);
            struct stat st {};
            if (::lstat(entry_path.c_str(), &st) != 0)
            {
                ++unreadable;
                if (error_examples.size() < 3)
                {
                    error_examples.push_back(entry_path + ": " + std::strerror(errno));
                }
            }
            else if (S_ISDIR(st.st_mode))
            {
                ++directories;
                if (options.max_depth && depth >= *options.max_depth)
                {
                    it.disable_recursion_pending();
                    depth_limited = true;
                }
            }
            else if (S_ISLNK(st.st_mode))
            {
                ++symlinks;
            }
            else if (S_ISREG(st.st_mode))
            {
                ++files;
                const bool first_link = st.st_nlink <= 1 || seen_inodes.emplace(st.st_dev, st.st_ino).second;
                if (!first_link)
                {
                    ++hardlink_duplicates;
                }
                else
                {
                    const auto size = static_cast<std::uint64_t>(st.st_size);
                    total_bytes += size;
                    allocated_bytes += static_cast<std::uint64_t>(st.st_blocks) * 512;
                    if (size == 0)
                    {
                        ++empty_files;
                    }

                    std::string extension = to_lowercase(entry.path().extension().string());
                    auto& ext_stats = extensions[extension.empty() ? "(none)" : extension];
                    ++ext_stats.count;
                    ext_stats.bytes += size;

                    if (options.top_count > 0)
                    {
                        if (largest.size() < options.top_count)
                        {
                            largest.push({size, entry_path});
                        }
                        else if (size > largest.top().size)
                        {
                            largest.pop();
                            largest.push({size, entry_path});
                        }
                    }

                    if (!newest || st.st_mtime > newest->first) newest = {st.st_mtime, entry_path};
                    if (!oldest || st.st_mtime < oldest->first) oldest = {st.st_mtime, entry_path};
                }
            }
            else
            {
                ++others;
            }

            if (++visited % 512 == 0)
            {
                progress.update("Scanning " + path.string() + "  " + format_thousands(visited) + " entries, " + format_size(total_bytes));
            }

            it.increment(ec);
            if (ec)
            {
                ++unreadable;
                if (error_examples.size() < 3)
                {
                    error_examples.push_back(ec.message());
                }
                ec.clear();
            }
        }
        progress.clear();
        section.add_uint("totalBytes", "Total Size", total_bytes, format_size_detailed(total_bytes));
        section.add_uint("allocatedBytes", "Allocated on Disk", allocated_bytes, format_size_detailed(allocated_bytes));
        section.add_uint("files", "Files", files, format_thousands(files));
        section.add_uint("directories", "Subdirectories", directories, format_thousands(directories));
        section.add_uint("symlinks", "Symlinks", symlinks, format_thousands(symlinks));
        if (others > 0)
        {
            section.add_uint("otherEntries", "Other Entries", others, format_thousands(others) + " (pipes, sockets, devices)");
        }
        if (empty_files > 0)
        {
            section.add_uint("emptyFiles", "Empty Files", empty_files, format_thousands(empty_files));
        }
        if (hardlink_duplicates > 0)
        {
            section.add_uint("hardLinkDuplicates", "Hard-link Duplicates", hardlink_duplicates, format_thousands(hardlink_duplicates) + " (counted once)");
        }
        section.add_uint("maxDepth", "Max Depth", deepest, std::to_string(deepest) + (depth_limited ? " (limited by --max-depth)" : ""));

        const std::time_t now = std::time(nullptr);
        auto relative_path = [&](const std::string& full)
        {
            const std::string prefix = path.string();
            if (full.size() > prefix.size() && full.compare(0, prefix.size(), prefix) == 0)
            {
                std::string rest = full.substr(prefix.size());
                if (!rest.empty() && rest[0] == '/') rest.erase(0, 1);
                return rest;
            }
            return full;
        };
        if (newest)
        {
            section.add_raw("newestFile", "Newest File", relative_path(newest->second) + "  (" + format_relative_time(newest->first, now) + ")", "{\"path\":" + json_string(newest->second) + ",\"modified\":" + json_string(format_time_iso(newest->first, 0)) + "}");
        }
        if (oldest && files > 1)
        {
            section.add_raw("oldestFile", "Oldest File", relative_path(oldest->second) + "  (" + format_relative_time(oldest->first, now) + ")", "{\"path\":" + json_string(oldest->second) + ",\"modified\":" + json_string(format_time_iso(oldest->first, 0)) + "}");
        }

        if (options.extended && !extensions.empty() && options.top_count > 0)
        {
            std::vector<std::pair<std::string, ExtensionStats>> sorted(extensions.begin(), extensions.end());
            std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b)
            {
                return a.second.bytes != b.second.bytes ? a.second.bytes > b.second.bytes : a.first < b.first;
            });
            Section by_type("byExtension", "By Extension");
            by_type.list_key = "byExtension";
            const std::size_t limit = std::min<std::size_t>(sorted.size(), std::max<std::size_t>(options.top_count, 5));
            for (std::size_t i = 0; i < limit; ++i)
            {
                Section item;
                item.add_uint("bytes", "Size", sorted[i].second.bytes, format_size(sorted[i].second.bytes));
                item.add_uint("count", "Files", sorted[i].second.count, plural(sorted[i].second.count, "file"));
                item.add_string("extension", "Extension", sorted[i].first);
                by_type.items.push_back(std::move(item));
            }
            section.children.push_back(std::move(by_type));
        }

        if (options.extended && !largest.empty())
        {
            std::vector<FileEntry> top;
            while (!largest.empty())
            {
                top.push_back(largest.top());
                largest.pop();
            }
            std::reverse(top.begin(), top.end());
            Section biggest("largestFiles", "Largest Files");
            biggest.list_key = "largestFiles";
            for (const auto& file : top)
            {
                Section item;
                item.add_uint("bytes", "Size", file.size, format_size(file.size));
                item.add_raw("path", "Path", relative_path(file.path), json_string(file.path));
                biggest.items.push_back(std::move(item));
            }
            section.children.push_back(std::move(biggest));
        }

        if (unreadable > 0)
        {
            std::string message = plural(unreadable, "entry", "entries") + " could not be read";
            if (!error_examples.empty())
            {
                message += " (e.g. " + join(error_examples, "; ") + ")";
            }
            warnings.push_back(message + ".");
        }
        return section;
    }
}
