#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include "file_probe/image.hpp"
#include "file_probe/utils.hpp"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_LINEAR
#include "others/stb_image.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace file_probe
{
    bool ExifInfo::empty() const
    {
        return !make && !model && !lens && !software && !date_taken && !orientation && !exposure_time && !f_number && !iso && !focal_length && !flash_fired && !latitude && !longitude && !altitude;
    }

    namespace
    {
        std::optional<ImageInfo> probe_webp(const std::vector<unsigned char>& d)
        {
            if (d.size() < 30 || std::memcmp(d.data(), "RIFF", 4) != 0 || std::memcmp(d.data() + 8, "WEBP", 4) != 0)
            {
                return std::nullopt;
            }
            ImageInfo info;
            info.decoder = "WebP header";
            if (std::memcmp(d.data() + 12, "VP8X", 4) == 0)
            {
                info.width = 1 + (d[24] | (d[25] << 8) | (d[26] << 16));
                info.height = 1 + (d[27] | (d[28] << 8) | (d[29] << 16));
                info.channels = (d[20] & 0x10) ? 4 : 3;
            }
            else if (std::memcmp(d.data() + 12, "VP8L", 4) == 0 && d[20] == 0x2F)
            {
                const std::uint32_t bits = d[21] | (d[22] << 8) | (d[23] << 16) | (static_cast<std::uint32_t>(d[24]) << 24);
                info.width = 1 + static_cast<int>(bits & 0x3FFF);
                info.height = 1 + static_cast<int>((bits >> 14) & 0x3FFF);
                info.channels = ((bits >> 28) & 1) ? 4 : 3;
            }
            else if (std::memcmp(d.data() + 12, "VP8 ", 4) == 0)
            {
                info.width = (d[26] | (d[27] << 8)) & 0x3FFF;
                info.height = (d[28] | (d[29] << 8)) & 0x3FFF;
                info.channels = 3;
            }
            else
            {
                return std::nullopt;
            }
            return info;
        }

        class TiffReader
        {
            public:
                TiffReader(const unsigned char* data, std::size_t size) : data_(data), size_(size) {}
                bool init()
                {
                    if (size_ < 8) return false;
                    if (data_[0] == 'I' && data_[1] == 'I') little_ = true;
                    else if (data_[0] == 'M' && data_[1] == 'M') little_ = false;
                    else return false;
                    return u16(2) == 42;
                }

                bool in_range(std::size_t offset, std::size_t length) const
                {
                    return offset <= size_ && length <= size_ - offset;
                }

                std::uint32_t u16(std::size_t offset) const
                {
                    if (!in_range(offset, 2)) return 0;
                    return little_ ? (data_[offset] | (data_[offset + 1] << 8)) : ((data_[offset] << 8) | data_[offset + 1]);
                }

                std::uint32_t u32(std::size_t offset) const
                {
                    if (!in_range(offset, 4)) return 0;
                    if (little_)
                    {
                        return data_[offset] | (data_[offset + 1] << 8) | (data_[offset + 2] << 16) | (static_cast<std::uint32_t>(data_[offset + 3]) << 24);
                    }
                    return (static_cast<std::uint32_t>(data_[offset]) << 24) | (data_[offset + 1] << 16) | (data_[offset + 2] << 8) | data_[offset + 3];
                }

                struct Entry
                {
                    std::uint32_t tag;
                    std::uint32_t type;
                    std::uint32_t count;
                    std::size_t value_offset;
                };

                static std::size_t type_size(std::uint32_t type)
                {
                    switch (type)
                    {
                        case 1: case 2: case 6: case 7: return 1;
                        case 3: case 8: return 2;
                        case 4: case 9: case 11: return 4;
                        case 5: case 10: case 12: return 8;
                        default: return 0;
                    }
                }

                std::vector<Entry> read_ifd(std::size_t offset) const
                {
                    std::vector<Entry> entries;
                    if (!in_range(offset, 2))
                        return entries;
                    const std::uint32_t count = u16(offset);
                    if (count > 1000)
                        return entries;
                    for (std::uint32_t i = 0; i < count; ++i)
                    {
                        const std::size_t entry = offset + 2 + i * 12;
                        if (!in_range(entry, 12))
                            break;
                        Entry e {u16(entry), u16(entry + 2), u32(entry + 4), 0};
                        const std::size_t bytes = type_size(e.type) * static_cast<std::size_t>(e.count);
                        if (type_size(e.type) == 0)
                            continue;
                        e.value_offset = bytes <= 4 ? entry + 8 : u32(entry + 8);
                        if (!in_range(e.value_offset, bytes))
                            continue;
                        entries.push_back(e);
                    }
                    return entries;
                }

                std::uint32_t first_ifd() const
                {
                    return u32(4);
                }

                std::optional<std::string> string_value(const Entry& e) const
                {
                    if (e.type != 2 || e.count == 0)
                        return std::nullopt;
                    std::string value(reinterpret_cast<const char*>(data_ + e.value_offset), e.count);
                    value = trim(value.substr(0, value.find('\0')));
                    if (value.empty() || !is_valid_utf8(value))
                        return std::nullopt;
                    return value;
                }

                std::optional<std::uint32_t> uint_value(const Entry& e, std::uint32_t index = 0) const
                {
                    if (index >= e.count)
                        return std::nullopt;
                    switch (e.type)
                    {
                        case 1: case 7: return data_[e.value_offset + index];
                        case 3: return u16(e.value_offset + index * 2);
                        case 4: return u32(e.value_offset + index * 4);
                        default: return std::nullopt;
                    }
                }

                std::optional<double> rational_value(const Entry& e, std::uint32_t index = 0) const
                {
                    if (index >= e.count)
                        return std::nullopt;
                    if (e.type == 5 || e.type == 10)
                    {
                        const std::size_t offset = e.value_offset + index * 8;
                        double numerator = 0, denominator = 0;
                        if (e.type == 5)
                        {
                            numerator = u32(offset);
                            denominator = u32(offset + 4);
                        }
                        else
                        {
                            numerator = static_cast<std::int32_t>(u32(offset));
                            denominator = static_cast<std::int32_t>(u32(offset + 4));
                        }
                        if (denominator == 0)
                            return std::nullopt;
                        return numerator / denominator;
                    }
                    if (auto value = uint_value(e, index))
                        return static_cast<double>(*value);
                    return std::nullopt;
                }

                std::pair<std::uint32_t, std::uint32_t> rational_parts(const Entry& e) const
                {
                    if (e.type != 5 || e.count == 0)
                        return {0, 0};
                    return {u32(e.value_offset), u32(e.value_offset + 4)};
                }

            private:
                const unsigned char* data_;
                std::size_t size_;
                bool little_ = true;
        };

        std::string format_exposure(std::uint32_t numerator, std::uint32_t denominator)
        {
            if (denominator == 0) return {};
            const double seconds = static_cast<double>(numerator) / denominator;
            if (seconds >= 1.0 || numerator == 0)
            {
                return format_fixed(seconds, seconds == std::floor(seconds) ? 0 : 1) + " s";
            }
            return "1/" + std::to_string(static_cast<unsigned>(std::lround(1.0 / seconds))) + " s";
        }
    }

    std::optional<ExifInfo> parse_tiff_exif(const unsigned char* data, std::size_t size)
    {
        TiffReader tiff(data, size);
        if (!tiff.init())
        {
            return std::nullopt;
        }

        ExifInfo exif;
        std::optional<std::size_t> exif_ifd;
        std::optional<std::size_t> gps_ifd;

        for (const auto& e : tiff.read_ifd(tiff.first_ifd()))
        {
            switch (e.tag)
            {
                case 0x010F: exif.make = tiff.string_value(e); break;
                case 0x0110: exif.model = tiff.string_value(e); break;
                case 0x0131: exif.software = tiff.string_value(e); break;
                case 0x0132: if (!exif.date_taken) exif.date_taken = tiff.string_value(e); break;
                case 0x0112: if (auto v = tiff.uint_value(e)) exif.orientation = static_cast<int>(*v); break;
                case 0x8769: if (auto v = tiff.uint_value(e)) exif_ifd = *v; break;
                case 0x8825: if (auto v = tiff.uint_value(e)) gps_ifd = *v; break;
                default: break;
            }
        }

        if (exif_ifd)
        {
            for (const auto& e : tiff.read_ifd(*exif_ifd))
            {
                switch (e.tag)
                {
                    case 0x9003: if (auto v = tiff.string_value(e)) exif.date_taken = v; break;
                    case 0x829A:
                    {
                        const auto parts = tiff.rational_parts(e);
                        const std::string text = format_exposure(parts.first, parts.second);
                        if (!text.empty()) exif.exposure_time = text;
                        break;
                    }
                    case 0x829D: exif.f_number = tiff.rational_value(e); break;
                    case 0x8827: if (auto v = tiff.uint_value(e)) exif.iso = *v; break;
                    case 0x920A: exif.focal_length = tiff.rational_value(e); break;
                    case 0x9209: if (auto v = tiff.uint_value(e)) exif.flash_fired = (*v & 1) != 0; break;
                    case 0xA434: exif.lens = tiff.string_value(e); break;
                    default: break;
                }
            }
        }

        if (gps_ifd)
        {
            std::optional<char> lat_ref, lon_ref;
            std::optional<double> lat, lon, alt;
            bool below_sea = false;
            auto dms = [&](const TiffReader::Entry& e) -> std::optional<double>
            {
                if (e.count < 3)
                    return std::nullopt;
                auto d = tiff.rational_value(e, 0);
                auto m = tiff.rational_value(e, 1);
                auto s = tiff.rational_value(e, 2);
                if (!d || !m || !s)
                    return std::nullopt;
                return *d + *m / 60.0 + *s / 3600.0;
            };
            for (const auto& e : tiff.read_ifd(*gps_ifd))
            {
                switch (e.tag)
                {
                    case 1: if (auto v = tiff.string_value(e)) lat_ref = (*v)[0]; break;
                    case 2: lat = dms(e); break;
                    case 3: if (auto v = tiff.string_value(e)) lon_ref = (*v)[0]; break;
                    case 4: lon = dms(e); break;
                    case 5: if (auto v = tiff.uint_value(e)) below_sea = *v == 1; break;
                    case 6: alt = tiff.rational_value(e); break;
                    default: break;
                }
            }
            if (lat && lon && !(*lat == 0.0 && *lon == 0.0))
            {
                exif.latitude = (lat_ref && *lat_ref == 'S') ? -*lat : *lat;
                exif.longitude = (lon_ref && *lon_ref == 'W') ? -*lon : *lon;
            }
            if (alt)
            {
                exif.altitude = below_sea ? -*alt : *alt;
            }
        }

        if (exif.empty())
        {
            return std::nullopt;
        }
        return exif;
    }

    std::optional<ExifInfo> read_exif(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            return std::nullopt;
        }

        unsigned char start[4] = {0};
        file.read(reinterpret_cast<char*>(start), 4);
        if (file.gcount() < 4)
        {
            return std::nullopt;
        }

        if ((start[0] == 'I' && start[1] == 'I') || (start[0] == 'M' && start[1] == 'M'))
        {
            auto data = read_file_bytes(path.string(), 32 << 20);
            if (!data)
                return std::nullopt;
            return parse_tiff_exif(data->data(), data->size());
        }

        if (start[0] != 0xFF || start[1] != 0xD8)
        {
            return std::nullopt;
        }

        file.seekg(2, std::ios::beg);
        for (int guard = 0; guard < 64; ++guard)
        {
            unsigned char marker[4];
            file.read(reinterpret_cast<char*>(marker), 4);
            if (file.gcount() < 4 || marker[0] != 0xFF)
            {
                return std::nullopt;
            }
            if (marker[1] == 0xDA || marker[1] == 0xD9)
            {
                return std::nullopt;
            }
            const std::size_t length = (marker[2] << 8) | marker[3];
            if (length < 2)
            {
                return std::nullopt;
            }
            if (marker[1] == 0xE1 && length > 8)
            {
                std::vector<unsigned char> segment(length - 2);
                file.read(reinterpret_cast<char*>(segment.data()), static_cast<std::streamsize>(segment.size()));
                if (static_cast<std::size_t>(file.gcount()) != segment.size())
                {
                    return std::nullopt;
                }
                if (std::memcmp(segment.data(), "Exif\0\0", 6) == 0)
                {
                    return parse_tiff_exif(segment.data() + 6, segment.size() - 6);
                }
                continue;
            }
            file.seekg(static_cast<std::streamoff>(length - 2), std::ios::cur);
        }
        return std::nullopt;
    }

    std::optional<ImageInfo> probe_image(const std::filesystem::path& path)
    {
        const std::string native = path.string();
        int width = 0, height = 0, channels = 0;
        if (stbi_info(native.c_str(), &width, &height, &channels) != 0)
        {
            ImageInfo info;
            info.width = width;
            info.height = height;
            info.channels = channels;
            info.high_bit_depth = stbi_is_16_bit(native.c_str()) != 0;
            info.decoder = "stb_image";
            return info;
        }

        if (auto header = read_file_bytes(native, 64))
        {
            if (auto webp = probe_webp(*header))
            {
                return webp;
            }
        }
        return std::nullopt;
    }

    std::string orientation_name(int orientation)
    {
        switch (orientation)
        {
            case 1: return "Normal";
            case 2: return "Mirrored horizontally";
            case 3: return "Rotated 180°";
            case 4: return "Mirrored vertically";
            case 5: return "Mirrored horizontally, rotated 270° CW";
            case 6: return "Rotated 90° CW";
            case 7: return "Mirrored horizontally, rotated 90° CW";
            case 8: return "Rotated 270° CW";
            default: return "Unknown (" + std::to_string(orientation) + ")";
        }
    }

    Section exif_section(const ExifInfo& exif)
    {
        Section section("exif", "EXIF");
        if (exif.make || exif.model)
        {
            std::string camera = exif.make.value_or("");
            if (exif.model)
            {
                if (!camera.empty() && exif.model->rfind(camera, 0) != 0)
                    camera += " ";
                else
                    camera.clear();
                camera += *exif.model;
            }
            section.add_string("camera", "Camera", camera);
        }
        if (exif.lens) section.add_string("lens", "Lens", *exif.lens);
        if (exif.date_taken) section.add_string("dateTaken", "Date Taken", *exif.date_taken);
        if (exif.exposure_time) section.add_string("exposureTime", "Exposure", *exif.exposure_time);
        if (exif.f_number) section.add_real("fNumber", "Aperture", *exif.f_number, "f/" + format_fixed(*exif.f_number, 1));
        if (exif.iso) section.add_uint("iso", "ISO", *exif.iso);
        if (exif.focal_length) section.add_real("focalLength", "Focal Length", *exif.focal_length, format_fixed(*exif.focal_length, 1) + " mm");
        if (exif.flash_fired) section.add_bool("flash", "Flash Fired", *exif.flash_fired);
        if (exif.orientation) section.add_int("orientation", "Orientation", *exif.orientation, orientation_name(*exif.orientation));
        if (exif.software) section.add_string("software", "Software", *exif.software);
        if (exif.latitude && exif.longitude)
        {
            const std::string coordinates = format_fixed(*exif.latitude, 6) + ", " + format_fixed(*exif.longitude, 6);
            section.add_raw("gps", "GPS", coordinates + "  (https://www.openstreetmap.org/?mlat=" + format_fixed(*exif.latitude, 6) + "&mlon=" + format_fixed(*exif.longitude, 6) + ")", "{\"latitude\":" + format_fixed(*exif.latitude, 6) + ",\"longitude\":" + format_fixed(*exif.longitude, 6) + "}");
        }
        if (exif.altitude) section.add_real("altitude", "Altitude", *exif.altitude, format_fixed(*exif.altitude, 1) + " m");
        return section;
    }
}
