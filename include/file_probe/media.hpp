#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "file_probe/types.hpp"

namespace file_probe
{
    struct MediaStream {
        int index = 0;
        std::string kind;  // video, audio, subtitle, data, attachment, cover art
        std::string codec;
        std::string codec_long;
        std::optional<std::string> profile;
        std::optional<std::string> language;
        std::optional<std::string> title;
        bool is_default = false;
        std::int64_t bit_rate = 0;
        // video
        int width = 0;
        int height = 0;
        double frame_rate = 0.0;
        std::optional<std::string> pixel_format;
        // audio
        int sample_rate = 0;
        int channels = 0;
        std::optional<std::string> channel_layout;
        std::optional<std::string> sample_format;
    };

    struct MediaInfo {
        std::string format;
        std::string format_long;
        std::optional<double> duration_seconds;
        std::int64_t bit_rate = 0;
        unsigned chapters = 0;
        std::vector<MediaStream> streams;
        std::vector<std::pair<std::string, std::string>> tags;
    };

    bool media_support_available();
    std::optional<MediaInfo> probe_media(const std::filesystem::path& path);
    Section media_section(const MediaInfo& info);
}
