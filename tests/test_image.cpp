#include <cmath>
#include "framework.hpp"
#include "file_probe/image.hpp"

using namespace file_probe;
using test::Bytes;

namespace {
    // Minimal PNG: signature + IHDR (CRC is not validated by the probe).
    Bytes png(std::uint32_t width, std::uint32_t height, unsigned bit_depth, unsigned color_type) {
        Bytes b;
        b.str("\x89PNG\r\n\x1A\n").u32be(13).str("IHDR").u32be(width).u32be(height);
        b.u8(bit_depth).u8(color_type).u8(0).u8(0).u8(0).u32be(0);
        b.u32be(0).str("IEND").u32be(0xAE426082);
        return b;
    }

    // Little-endian TIFF/EXIF block: IFD0 {Make, Model, Orientation, ExifIFD, GPS},
    // Exif IFD {ExposureTime, FNumber, ISO}, GPS IFD {LatRef, Lat, LonRef, Lon}.
    Bytes tiff_with_exif() {
        Bytes t;
        t.str("II").u16(42).u32(8);
        // IFD0 at 8: 5 entries -> 2 + 5*12 + 4 = 66 bytes -> ends at 74
        t.u16(5);
        t.u16(0x010F).u16(2).u32(6).u32(200);   // Make "Canon" (6 bytes incl. NUL) @200
        t.u16(0x0110).u16(2).u32(10).u32(210);  // Model "Canon EOS" @210
        t.u16(0x0112).u16(3).u32(1).u16(6).u16(0);
        t.u16(0x8769).u16(4).u32(1).u32(74);    // Exif IFD @74
        t.u16(0x8825).u16(4).u32(1).u32(120);   // GPS IFD @120
        t.u32(0);
        // Exif IFD at 74: 3 entries -> 2 + 36 + 4 = 42 -> ends at 116
        t.u16(3);
        t.u16(0x829A).u16(5).u32(1).u32(230);   // ExposureTime 1/250 @230
        t.u16(0x829D).u16(5).u32(1).u32(238);   // FNumber 28/10 @238
        t.u16(0x8827).u16(3).u32(1).u16(400).u16(0);
        t.u32(0);
        t.fill(120 - t.size());
        // GPS IFD at 120: 4 entries -> 2 + 48 + 4 = 54 -> ends at 174
        t.u16(4);
        t.u16(1).u16(2).u32(2).str("N").u8(0).u16(0);
        t.u16(2).u16(5).u32(3).u32(250);        // Lat @250
        t.u16(3).u16(2).u32(2).str("W").u8(0).u16(0);
        t.u16(4).u16(5).u32(3).u32(274);        // Lon @274
        t.u32(0);
        t.fill(200 - t.size());
        t.str("Canon").u8(0).fill(4);           // @200..209
        t.str("Canon EOS").u8(0);               // @210..219
        t.fill(230 - t.size());
        t.u32(1).u32(250);                      // @230
        t.u32(28).u32(10);                      // @238
        t.fill(250 - t.size());
        t.u32(50).u32(1).u32(30).u32(1).u32(0).u32(1);  // 50° 30' 0"
        t.u32(14).u32(1).u32(15).u32(1).u32(0).u32(1);  // 14° 15' 0"
        return t;
    }
}

TEST(png_dimensions_and_channels) {
    const auto rgba = probe_image(test::write_bytes("rgba.png", png(3, 2, 8, 6).data));
    CHECK(rgba.has_value());
    CHECK_EQ(rgba->width, 3);
    CHECK_EQ(rgba->height, 2);
    CHECK_EQ(rgba->channels, 4);
    CHECK(!rgba->high_bit_depth);

    const auto gray16 = probe_image(test::write_bytes("gray16.png", png(640, 480, 16, 0).data));
    CHECK(gray16.has_value());
    CHECK_EQ(gray16->channels, 1);
    CHECK(gray16->high_bit_depth);
}

TEST(bmp_dimensions) {
    Bytes bmp;
    bmp.str("BM").u32(54).u32(0).u32(54);
    bmp.u32(40).u32(17).u32(9).u16(1).u16(24).u32(0).u32(0).u32(2835).u32(2835).u32(0).u32(0);
    const auto info = probe_image(test::write_bytes("image.bmp", bmp.data));
    CHECK(info.has_value());
    CHECK_EQ(info->width, 17);
    CHECK_EQ(info->height, 9);
}

TEST(webp_dimensions) {
    Bytes vp8x;
    vp8x.str("RIFF").u32(30).str("WEBP").str("VP8X").u32(10).u8(0x10).fill(3);
    vp8x.u8(1919 & 0xFF).u8((1919 >> 8) & 0xFF).u8(0).u8(1079 & 0xFF).u8((1079 >> 8) & 0xFF).u8(0);
    const auto extended = probe_image(test::write_bytes("extended.webp", vp8x.data));
    CHECK(extended.has_value());
    CHECK_EQ(extended->width, 1920);
    CHECK_EQ(extended->height, 1080);
    CHECK_EQ(extended->channels, 4);

    Bytes lossless;
    const std::uint32_t bits = (99u) | (49u << 14);  // 100x50, no alpha
    lossless.str("RIFF").u32(30).str("WEBP").str("VP8L").u32(10).u8(0x2F).u32(bits).fill(5);
    const auto vp8l = probe_image(test::write_bytes("lossless.webp", lossless.data));
    CHECK(vp8l.has_value());
    CHECK_EQ(vp8l->width, 100);
    CHECK_EQ(vp8l->height, 50);
}

TEST(image_probe_rejects_garbage) {
    CHECK(!probe_image(test::write_file("garbage.png", "not an image at all")));
    CHECK(!probe_image(test::temp_dir() / "missing.png"));
}

TEST(exif_from_tiff_block) {
    const auto t = tiff_with_exif();
    const auto exif = parse_tiff_exif(t.data.data(), t.size());
    CHECK(exif.has_value());
    if (!exif) return;
    CHECK_EQ(exif->make.value_or(""), "Canon");
    CHECK_EQ(exif->model.value_or(""), "Canon EOS");
    CHECK_EQ(exif->orientation.value_or(0), 6);
    CHECK_EQ(exif->exposure_time.value_or(""), "1/250 s");
    CHECK(exif->f_number && std::abs(*exif->f_number - 2.8) < 1e-9);
    CHECK_EQ(exif->iso.value_or(0), 400u);
    CHECK(exif->latitude && std::abs(*exif->latitude - 50.5) < 1e-9);
    CHECK(exif->longitude && std::abs(*exif->longitude + 14.25) < 1e-9);
}

TEST(exif_from_jpeg_file) {
    const auto t = tiff_with_exif();
    Bytes jpeg;
    jpeg.u8(0xFF).u8(0xD8);
    jpeg.u8(0xFF).u8(0xE0).u16be(16).str("JFIF").u8(0).fill(9);  // APP0 before APP1
    jpeg.u8(0xFF).u8(0xE1).u16be(static_cast<unsigned>(2 + 6 + t.size())).str("Exif").u8(0).u8(0).append(t);
    jpeg.u8(0xFF).u8(0xD9);
    const auto exif = read_exif(test::write_bytes("photo.jpg", jpeg.data));
    CHECK(exif.has_value());
    CHECK_EQ(exif ? exif->model.value_or("") : "", "Canon EOS");

    // Same block as a TIFF file.
    CHECK(read_exif(test::write_bytes("photo.tif", t.data)).has_value());
}

TEST(exif_section_rendering) {
    ExifInfo exif;
    exif.make = "Canon";
    exif.model = "Canon EOS R6";
    exif.f_number = 1.8;
    exif.latitude = 50.0;
    exif.longitude = 14.0;
    const auto section = exif_section(exif);
    CHECK_EQ(section.find("camera")->text, "Canon EOS R6");  // make not repeated
    CHECK_EQ(section.find("fNumber")->text, "f/1.8");
    CHECK_CONTAINS(section.find("gps")->text, "openstreetmap.org");
    CHECK(test::is_valid_json(section.find("gps")->json));

    ExifInfo other;
    other.make = "NIKON";
    other.model = "D750";
    CHECK_EQ(exif_section(other).find("camera")->text, "NIKON D750");
}

TEST(exif_rejects_garbage) {
    std::vector<unsigned char> junk(64, 0xAB);
    CHECK(!parse_tiff_exif(junk.data(), junk.size()));
    unsigned char header[8] = {'I', 'I', 42, 0, 0xFF, 0xFF, 0xFF, 0x7F};  // IFD far outside
    CHECK(!parse_tiff_exif(header, sizeof(header)));
    // IFD claiming 1000 entries in a tiny buffer.
    unsigned char huge[12] = {'I', 'I', 42, 0, 8, 0, 0, 0, 0xE8, 0x03, 0, 0};
    CHECK(!parse_tiff_exif(huge, sizeof(huge)));
    CHECK(!read_exif(test::write_file("not.jpg", "\xFF\xD8\xFF\xE1\x00")));
}

TEST(orientation_names) {
    CHECK_EQ(orientation_name(1), "Normal");
    CHECK_EQ(orientation_name(6), "Rotated 90° CW");
    CHECK_EQ(orientation_name(42), "Unknown (42)");
}
