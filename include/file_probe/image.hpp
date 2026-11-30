#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
#include "file_probe/types.hpp"

namespace file_probe
{
    struct ImageInfo {
        int width = 0;
        int height = 0;
        int channels = 0;  // 0 = unknown
        bool high_bit_depth = false;
        std::string decoder;
    };

    struct ExifInfo {
        std::optional<std::string> make;
        std::optional<std::string> model;
        std::optional<std::string> lens;
        std::optional<std::string> software;
        std::optional<std::string> date_taken;
        std::optional<int> orientation;
        std::optional<std::string> exposure_time;
        std::optional<double> f_number;
        std::optional<unsigned> iso;
        std::optional<double> focal_length;
        std::optional<bool> flash_fired;
        std::optional<double> latitude;
        std::optional<double> longitude;
        std::optional<double> altitude;
        bool empty() const;
    };

    std::optional<ImageInfo> probe_image(const std::filesystem::path& path);
    std::optional<ExifInfo> read_exif(const std::filesystem::path& path);
    std::optional<ExifInfo> parse_tiff_exif(const unsigned char* data, std::size_t size);
    std::string orientation_name(int orientation);
    Section exif_section(const ExifInfo& exif);
}
