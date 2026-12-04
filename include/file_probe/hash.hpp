#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include "file_probe/types.hpp"

namespace file_probe
{
    enum class HashAlgorithm
    {
        Md5, Sha1, Sha256
    };

    struct HashResult
    {
        std::optional<std::string> md5;
        std::optional<std::string> sha1;
        std::optional<std::string> sha256;
    };

    using HashProgress = std::function<void(std::uint64_t processed)>;
    std::optional<HashResult> compute_hashes(const std::filesystem::path& path, const HashSelection& selection, const HashProgress& progress = nullptr);
    std::optional<std::string> compute_sha256(const std::filesystem::path& path);
    std::string hash_hex(HashAlgorithm algorithm, const void* data, std::size_t length);
    std::optional<HashAlgorithm> algorithm_for_digest(const std::string& hex_digest);
    std::string algorithm_name(HashAlgorithm algorithm);
}
