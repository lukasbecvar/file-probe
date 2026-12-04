#include <cmath>
#include "framework.hpp"
#include "file_probe/media.hpp"
#include "file_probe/collector.hpp"

using namespace file_probe;
using test::Bytes;

namespace {
    // PCM WAV: 16-bit mono, `rate` Hz, `seconds` of silence.
    Bytes make_wav(std::uint32_t rate, std::uint32_t seconds, unsigned channels = 1) {
        const std::uint32_t data_size = rate * seconds * 2 * channels;
        Bytes wav;
        wav.str("RIFF").u32(36 + data_size).str("WAVE");
        wav.str("fmt ").u32(16).u16(1).u16(channels).u32(rate).u32(rate * 2 * channels).u16(2 * channels).u16(16);
        wav.str("data").u32(data_size).fill(data_size);
        return wav;
    }
}

TEST(media_probe_wav) {
    if (!media_support_available()) SKIP("built without FFmpeg");
    const auto info = probe_media(test::write_bytes("tone.wav", make_wav(8000, 2, 2).data));
    CHECK(info.has_value());
    if (!info) return;
    CHECK_EQ(info->format, "wav");
    CHECK(info->duration_seconds && std::abs(*info->duration_seconds - 2.0) < 0.01);
    CHECK_EQ(info->streams.size(), 1u);
    if (info->streams.empty()) return;
    const auto& stream = info->streams.front();
    CHECK_EQ(stream.kind, "audio");
    CHECK_EQ(stream.codec, "pcm_s16le");
    CHECK_EQ(stream.sample_rate, 8000);
    CHECK_EQ(stream.channels, 2);
    // Without a WAVE_FORMAT_EXTENSIBLE channel mask FFmpeg reports an unspecified layout.
    const std::string layout = stream.channel_layout.value_or("");
    CHECK(layout == "stereo" || layout == "2 channels");
}

TEST(media_section_layout) {
    MediaInfo info;
    info.format = "matroska,webm";
    info.format_long = "Matroska / WebM";
    info.duration_seconds = 3725.25;
    info.bit_rate = 4500000;
    info.chapters = 3;
    info.tags = {{"title", "Film"}, {"album_artist", "Někdo"}};
    MediaStream video;
    video.index = 0;
    video.kind = "video";
    video.codec = "h264";
    video.width = 1920;
    video.height = 1080;
    video.frame_rate = 23.976;
    MediaStream audio;
    audio.index = 1;
    audio.kind = "audio";
    audio.codec = "opus";
    audio.sample_rate = 48000;
    audio.channels = 6;
    audio.channel_layout = "5.1";
    audio.language = "cze";
    info.streams = {video, audio};

    const auto section = media_section(info);
    CHECK_EQ(section.find("container")->text, "Matroska / WebM (matroska,webm)");
    CHECK_CONTAINS(section.find("durationSeconds")->text, "1:02:05.250");
    CHECK_CONTAINS(section.find("durationSeconds")->text, "1 hour 2 minutes 5 seconds");
    CHECK_EQ(section.find("resolution")->text, "1920x1080");
    CHECK_EQ(section.find("bitRate")->text, "4.50 Mb/s");
    CHECK_EQ(section.find("chapters")->json, "3");
    CHECK_EQ(section.items.size(), 2u);
    CHECK_EQ(section.list_key, "streams");
    CHECK_EQ(section.items[0].find("frameRate")->text, "23.976 fps");
    CHECK_EQ(section.items[1].find("channels")->text, "6 (5.1)");
    CHECK_EQ(section.items[1].find("language")->text, "cze");
    const auto* tags = test::find_child(section, "tags");
    CHECK(tags != nullptr);
    CHECK_EQ(tags ? tags->find("albumArtist")->text : "", "Někdo");
}

TEST(media_report_via_collector) {
    if (!media_support_available()) SKIP("built without FFmpeg");
    const auto path = test::write_bytes("report.wav", make_wav(44100, 1).data);
    Options options;
    options.extended = true;
    options.hashes = HashSelection {false, false, false};
    const auto report = collect_report(path, options);
    CHECK_EQ(report.type, "Audio");
    CHECK_EQ(test::field_text(report, "content", "mime"), "audio/wav");
    CHECK(report.find_section("media") != nullptr);
}

TEST(media_corrupted_file_warns) {
    if (!media_support_available()) SKIP("built without FFmpeg");
    // Valid MP4 signature, garbage afterwards.
    std::string data = std::string("\0\0\0\x20" "ftypisom", 12) + std::string(200, '\x5A');
    const auto path = test::write_file("broken.mp4", data);
    Options options;
    options.extended = true;
    options.hashes = HashSelection {false, false, false};
    const auto report = collect_report(path, options);
    CHECK_EQ(report.type, "Video");
    CHECK(report.find_section("media") == nullptr);
    CHECK(test::has_warning(report.warnings, "Unable to read media information"));
}
