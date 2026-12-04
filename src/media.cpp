#include <memory>
#include <cstring>
#include <algorithm>
#include "file_probe/media.hpp"
#include "file_probe/utils.hpp"

#ifndef FILE_PROBE_NO_FFMPEG
extern "C"
{
    #include <libavutil/avutil.h>
    #include <libavutil/pixdesc.h>
    #include <libavutil/channel_layout.h>
    #include <libavcodec/avcodec.h>
    #include <libavformat/avformat.h>
}
#endif

namespace file_probe
{
#ifndef FILE_PROBE_NO_FFMPEG
    namespace
    {
        struct FormatContextDeleter
        {
            void operator()(AVFormatContext* ctx) const noexcept
            {
                if (ctx)
                {
                    avformat_close_input(&ctx);
                }
            }
        };
        using FormatContextPtr = std::unique_ptr<AVFormatContext, FormatContextDeleter>;

        std::optional<std::string> dict_value(AVDictionary* dict, const char* key)
        {
            const AVDictionaryEntry* entry = av_dict_get(dict, key, nullptr, 0);
            if (entry && entry->value && *entry->value)
            {
                return std::string(entry->value);
            }
            return std::nullopt;
        }

        std::string media_kind(const AVStream* stream)
        {
            if (stream->disposition & AV_DISPOSITION_ATTACHED_PIC)
            {
                return "cover art";
            }
            switch (stream->codecpar->codec_type)
            {
                case AVMEDIA_TYPE_VIDEO: return "video";
                case AVMEDIA_TYPE_AUDIO: return "audio";
                case AVMEDIA_TYPE_SUBTITLE: return "subtitle";
                case AVMEDIA_TYPE_ATTACHMENT: return "attachment";
                case AVMEDIA_TYPE_DATA: return "data";
                default: return "unknown";
            }
        }
    }

    bool media_support_available()
    {
        return true;
    }

    std::optional<MediaInfo> probe_media(const std::filesystem::path& path)
    {
        av_log_set_level(AV_LOG_QUIET);
        AVFormatContext* raw = nullptr;
        if (avformat_open_input(&raw, path.string().c_str(), nullptr, nullptr) != 0)
        {
            return std::nullopt;
        }
        FormatContextPtr context(raw);
        if (avformat_find_stream_info(context.get(), nullptr) < 0)
        {
            return std::nullopt;
        }

        MediaInfo info;
        if (context->iformat)
        {
            info.format = context->iformat->name ? context->iformat->name : "";
            info.format_long = context->iformat->long_name ? context->iformat->long_name : "";
        }
        if (context->duration != AV_NOPTS_VALUE && context->duration > 0)
        {
            info.duration_seconds = static_cast<double>(context->duration) / AV_TIME_BASE;
        }
        info.bit_rate = context->bit_rate;
        info.chapters = context->nb_chapters;

        for (unsigned idx = 0; idx < context->nb_streams; ++idx)
        {
            AVStream* stream = context->streams[idx];
            const AVCodecParameters* par = stream->codecpar;
            MediaStream out;
            out.index = static_cast<int>(idx);
            out.kind = media_kind(stream);
            out.codec = avcodec_get_name(par->codec_id);
            if (const AVCodecDescriptor* descriptor = avcodec_descriptor_get(par->codec_id); descriptor && descriptor->long_name)
            {
                out.codec_long = descriptor->long_name;
            }
            if (const char* profile = avcodec_profile_name(par->codec_id, par->profile))
            {
                out.profile = profile;
            }
            out.language = dict_value(stream->metadata, "language");
            if (out.language == std::optional<std::string>("und"))
            {
                out.language.reset();
            }
            out.title = dict_value(stream->metadata, "title");
            out.is_default = (stream->disposition & AV_DISPOSITION_DEFAULT) != 0;
            out.bit_rate = par->bit_rate;

            if (par->codec_type == AVMEDIA_TYPE_VIDEO)
            {
                out.width = par->width;
                out.height = par->height;
                const AVRational rate = av_guess_frame_rate(context.get(), stream, nullptr);
                if (rate.num > 0 && rate.den > 0 && !(stream->disposition & AV_DISPOSITION_ATTACHED_PIC))
                {
                    out.frame_rate = av_q2d(rate);
                }
                if (const char* pix = av_get_pix_fmt_name(static_cast<AVPixelFormat>(par->format)))
                {
                    out.pixel_format = pix;
                }
            }
            else if (par->codec_type == AVMEDIA_TYPE_AUDIO)
            {
                out.sample_rate = par->sample_rate;
                out.channels = par->ch_layout.nb_channels;
                char layout[128] = {0};
                if (av_channel_layout_describe(&par->ch_layout, layout, sizeof(layout)) > 0)
                {
                    out.channel_layout = layout;
                }
                if (const char* fmt = av_get_sample_fmt_name(static_cast<AVSampleFormat>(par->format)))
                {
                    out.sample_format = fmt;
                }
            }
            info.streams.push_back(std::move(out));
        }

        static const char* kTags[] = {
            "title", "artist", "album_artist", "album", "date", "track", "genre", "composer", "comment", "encoder", "creation_time", "copyright"
        };
        for (const char* tag : kTags)
        {
            if (auto value = dict_value(context->metadata, tag))
            {
                info.tags.emplace_back(tag, trim(*value));
            }
        }
        return info;
    }
#else
    bool media_support_available()
    {
        return false;
    }

    std::optional<MediaInfo> probe_media(const std::filesystem::path&)
    {
        return std::nullopt;
    }
#endif

    namespace
    {
        std::string tag_label(const std::string& tag)
        {
            if (tag == "album_artist")
                return "Album Artist";
            if (tag == "creation_time")
                return "Creation Time";
            std::string label = tag;
            if (!label.empty()) label[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(label[0])));
            return label;
        }

        std::string tag_key(const std::string& tag)
        {
            if (tag == "album_artist")
                return "albumArtist";
            if (tag == "creation_time")
                return "creationTime";
            return tag;
        }

        std::string format_frame_rate(double fps)
        {
            if (std::abs(fps - static_cast<double>(static_cast<long long>(fps + 0.5))) < 0.005)
            {
                return std::to_string(static_cast<long long>(fps + 0.5)) + " fps";
            }
            return format_fixed(fps, 3) + " fps";
        }
    }

    Section media_section(const MediaInfo& info)
    {
        Section section("media", "Media");
        if (!info.format.empty())
        {
            section.add_string("container", "Container", info.format_long.empty() ? info.format : info.format_long + " (" + info.format + ")");
        }
        if (info.duration_seconds)
        {
            section.add_real("durationSeconds", "Duration", *info.duration_seconds, format_duration_clock(*info.duration_seconds) + "  (" + format_duration_words(*info.duration_seconds) + ")");
        }
        if (info.bit_rate > 0)
        {
            section.add_int("bitRate", "Overall Bitrate", info.bit_rate, format_bitrate(info.bit_rate));
        }
        if (info.chapters > 0)
        {
            section.add_uint("chapters", "Chapters", info.chapters);
        }

        for (const auto& stream : info.streams)
        {
            if (stream.kind == "video" && stream.width > 0 && stream.height > 0)
            {
                section.add_string("resolution", "Resolution", std::to_string(stream.width) + "x" + std::to_string(stream.height));
                break;
            }
        }

        if (!info.tags.empty())
        {
            Section tags("tags", "Tags");
            for (const auto& tag : info.tags)
            {
                tags.add_string(tag_key(tag.first), tag_label(tag.first), tag.second);
            }
            section.children.push_back(std::move(tags));
        }

        section.list_key = "streams";
        section.list_title = "Streams";
        for (const auto& stream : info.streams)
        {
            Section item("", "#" + std::to_string(stream.index) + " " + stream.kind);
            item.add_uint("index", "Index", static_cast<std::uint64_t>(stream.index)).fields.back().text_visible = false;
            item.add_string("type", "Type", stream.kind).fields.back().text_visible = false;
            std::string codec = stream.codec;
            if (!stream.codec_long.empty() && stream.codec_long != stream.codec)
            {
                codec += " (" + stream.codec_long + ")";
            }
            item.add_string("codec", "Codec", codec);
            if (stream.profile) item.add_string("profile", "Profile", *stream.profile);
            if (stream.width > 0 && stream.height > 0)
            {
                item.add_string("resolution", "Resolution", std::to_string(stream.width) + "x" + std::to_string(stream.height));
                item.add_json_only("width", std::to_string(stream.width));
                item.add_json_only("height", std::to_string(stream.height));
            }
            if (stream.frame_rate > 0) item.add_real("frameRate", "Frame Rate", stream.frame_rate, format_frame_rate(stream.frame_rate));
            if (stream.pixel_format) item.add_string("pixelFormat", "Pixel Format", *stream.pixel_format);
            if (stream.sample_rate > 0) item.add_int("sampleRate", "Sample Rate", stream.sample_rate, std::to_string(stream.sample_rate) + " Hz");
            if (stream.channels > 0)
            {
                std::string text = std::to_string(stream.channels);
                if (stream.channel_layout) text += " (" + *stream.channel_layout + ")";
                item.add_int("channels", "Channels", stream.channels, text);
            }
            if (stream.sample_format) item.add_string("sampleFormat", "Sample Format", *stream.sample_format);
            if (stream.bit_rate > 0) item.add_int("bitRate", "Bitrate", stream.bit_rate, format_bitrate(stream.bit_rate));
            if (stream.language) item.add_string("language", "Language", *stream.language);
            if (stream.title) item.add_string("title", "Title", *stream.title);
            if (stream.is_default && info.streams.size() > 1) item.add_bool("default", "Default", true);
            section.items.push_back(std::move(item));
        }
        return section;
    }
}
