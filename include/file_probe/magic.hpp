#pragma once
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace file_probe
{
    constexpr std::size_t kSignatureProbeSize = 36 * 1024;

    struct Signature {
        std::string mime;
        std::string description;
        std::string category;  // Image, Video, Audio, Archive, Document, Executable, Text, Font, Database, ...
        std::vector<std::string> extensions;  // expected extensions; empty = do not check
    };

    struct ExtensionInfo {
        std::string category;
        std::string mime;
    };

    std::optional<Signature> detect_signature(const unsigned char* data, std::size_t size);
    std::optional<ExtensionInfo> lookup_extension(const std::filesystem::path& path);
    bool extension_matches(const Signature& signature, const std::filesystem::path& path);
}
