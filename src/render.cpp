#include <algorithm>
#include "file_probe/utils.hpp"
#include "file_probe/render.hpp"

namespace file_probe
{
    namespace
    {
        struct Palette
        {
            const char* reset = "";
            const char* bold = "";
            const char* header = "";
            const char* title = "";
            const char* key = "";
            const char* value = "";
            const char* dim = "";
            const char* warning = "";
            const char* error = "";
            const char* ok = "";
        };

        Palette make_palette(bool color)
        {
            Palette palette;
            if (color)
            {
                palette.reset = "\033[0m";
                palette.bold = "\033[1m";
                palette.header = "\033[1;36m";
                palette.title = "\033[1;33m";
                palette.key = "\033[1;34m";
                palette.value = "\033[32m";
                palette.dim = "\033[2m";
                palette.warning = "\033[1;33m";
                palette.error = "\033[1;31m";
                palette.ok = "\033[1;32m";
            }
            return palette;
        }

        std::size_t display_width(const std::string& text)
        {
            std::size_t width = 0;
            for (unsigned char c : text)
            {
                if ((c & 0xC0) != 0x80)
                {
                    ++width;
                }
            }
            return width;
        }

        std::string pad(const std::string& text, std::size_t width)
        {
            const std::size_t current = display_width(text);
            return current >= width ? text : text + std::string(width - current, ' ');
        }

        std::string pad_left(const std::string& text, std::size_t width)
        {
            const std::size_t current = display_width(text);
            return current >= width ? text : std::string(width - current, ' ') + text;
        }

        std::string sanitize(const std::string& text)
        {
            std::string out;
            out.reserve(text.size());
            for (unsigned char c : text)
            {
                if (c < 0x20 || c == 0x7F)
                {
                    out += '?';
                }
                else
                {
                    out += static_cast<char>(c);
                }
            }
            return out;
        }

        void render_section(std::ostream& out, const Section& section, const Palette& p, std::size_t indent);
        void render_fields(std::ostream& out, const std::vector<Field>& fields, const Palette& p, std::size_t indent)
        {
            std::size_t label_width = 0;
            for (const auto& field : fields)
            {
                if (field.text_visible)
                {
                    label_width = std::max(label_width, display_width(field.label));
                }
            }
            const std::string spaces(indent, ' ');
            for (const auto& field : fields)
            {
                if (!field.text_visible)
                {
                    continue;
                }
                const char* value_color = p.value;
                if (field.key == "verify")
                {
                    value_color = field.json.find("\"match\":true") != std::string::npos ? p.ok : p.error;
                }
                out << spaces << p.key << pad(field.label + ":", label_width + 1) << p.reset << "  " << value_color << sanitize(field.text) << p.reset << "\n";
            }
        }

        void render_items(std::ostream& out, const Section& section, const Palette& p, std::size_t indent)
        {
            if (section.items.empty())
            {
                return;
            }
            const std::string spaces(indent, ' ');
            const bool compact = std::all_of(section.items.begin(), section.items.end(), [](const Section& item) { return item.title.empty(); });

            if (compact)
            {
                std::vector<std::size_t> widths;
                for (const auto& item : section.items)
                {
                    std::size_t column = 0;
                    for (const auto& field : item.fields)
                    {
                        if (!field.text_visible) continue;
                        if (widths.size() <= column) widths.push_back(0);
                        widths[column] = std::max(widths[column], display_width(field.text));
                        ++column;
                    }
                }
                for (const auto& item : section.items)
                {
                    out << spaces;
                    std::size_t column = 0;
                    for (const auto& field : item.fields)
                    {
                        if (!field.text_visible) continue;
                        const bool last = column + 1 == widths.size();
                        const std::string text = sanitize(field.text);
                        if (column == 0)
                        {
                            out << p.value << pad_left(text, widths[column]) << p.reset;
                        }
                        else
                        {
                            out << (last ? text : pad(text, widths[column]));
                        }
                        if (!last) out << "  ";
                        ++column;
                    }
                    out << "\n";
                }
                return;
            }

            for (const auto& item : section.items)
            {
                out << spaces << p.bold << item.title << p.reset << "\n";
                render_fields(out, item.fields, p, indent + 2);
            }
        }

        void render_section(std::ostream& out, const Section& section, const Palette& p, std::size_t indent)
        {
            const std::string spaces(indent, ' ');
            out << spaces << p.title << section.title << p.reset << "\n";
            render_fields(out, section.fields, p, indent + 2);
            for (const auto& child : section.children)
            {
                render_section(out, child, p, indent + 2);
            }
            if (!section.items.empty())
            {
                if (!section.list_title.empty())
                {
                    out << std::string(indent + 2, ' ') << p.title << section.list_title << p.reset << "\n";
                    render_items(out, section, p, indent + 4);
                }
                else
                {
                    render_items(out, section, p, indent + 2);
                }
            }
        }

        class JsonWriter
        {
            public:
                explicit JsonWriter(bool pretty) : pretty_(pretty) {}
                void begin_object() { open('{'); }
                void end_object() { close('}'); }
                void begin_array() { open('['); }
                void end_array() { close(']'); }

                void key(const std::string& name)
                {
                    separator();
                    out_ += json_string(name);
                    out_ += pretty_ ? ": " : ":";
                    after_key_ = true;
                }

                void raw(const std::string& literal)
                {
                    separator();
                    out_ += literal;
                }

                const std::string& str() const { return out_; }

            private:
                void separator()
                {
                    if (after_key_)
                    {
                        after_key_ = false;
                        return;
                    }
                    if (!first_.empty())
                    {
                        if (!first_.back()) out_ += ',';
                        first_.back() = false;
                        newline();
                    }
                }

                void newline()
                {
                    if (pretty_)
                    {
                        out_ += '\n';
                        out_.append(first_.size() * 2, ' ');
                    }
                }

                void open(char bracket)
                {
                    separator();
                    out_ += bracket;
                    first_.push_back(true);
                }

                void close(char bracket)
                {
                    const bool empty = first_.back();
                    first_.pop_back();
                    if (!empty) newline();
                    out_ += bracket;
                }

                bool pretty_;
                bool after_key_ = false;
                std::vector<bool> first_;
                std::string out_;
        };

        void write_section_body(JsonWriter& json, const Section& section)
        {
            json.begin_object();
            for (const auto& field : section.fields)
            {
                json.key(field.key);
                json.raw(field.json);
            }
            for (const auto& child : section.children)
            {
                if (child.items.empty() || !child.fields.empty() || !child.children.empty())
                {
                    json.key(child.key);
                    write_section_body(json, child);
                }
                else
                {
                    json.key(child.list_key.empty() ? child.key : child.list_key);
                    json.begin_array();
                    for (const auto& item : child.items) write_section_body(json, item);
                    json.end_array();
                }
            }
            if (!section.items.empty() && !section.list_key.empty() && !(section.fields.empty() && section.children.empty() && section.key.empty()))
            {
                json.key(section.list_key);
                json.begin_array();
                for (const auto& item : section.items) write_section_body(json, item);
                json.end_array();
            }
            json.end_object();
        }

        void write_report(JsonWriter& json, const Report& report)
        {
            json.begin_object();
            json.key("path");
            json.raw(json_string(report.absolute_path.string()));
            json.key("input");
            json.raw(json_string(report.input_path.string()));
            json.key("exists");
            json.raw(report.exists ? "true" : "false");
            json.key("type");
            json.raw(json_string(report.error ? "Missing" : report.type));
            if (report.error)
            {
                json.key("error");
                json.raw(json_string(*report.error));
            }
            json.key("isSymlink");
            json.raw(report.is_symlink ? "true" : "false");
            for (const auto& section : report.sections)
            {
                if (section.key == "general")
                {
                    continue;
                }
                json.key(section.key);
                write_section_body(json, section);
            }
            json.key("warnings");
            json.begin_array();
            for (const auto& warning : report.warnings) json.raw(json_string(warning));
            json.end_array();
            json.end_object();
        }
    }

    void render_text(std::ostream& out, const Report& report, bool color)
    {
        const Palette p = make_palette(color);
        const std::string display_path = sanitize(report.absolute_path.string());

        if (report.error)
        {
            out << p.error << "Error: " << display_path << ": " << *report.error << p.reset << "\n";
            return;
        }

        out << p.header << "── " << display_path << " " << p.reset << "\n";
        for (const auto& section : report.sections)
        {
            render_section(out, section, p, 0);
        }
        if (!report.warnings.empty())
        {
            out << p.warning << "Warnings" << p.reset << "\n";
            for (const auto& warning : report.warnings)
            {
                out << "  " << p.warning << "! " << p.reset << sanitize(warning) << "\n";
            }
        }
    }

    std::string render_json(const Report& report, bool pretty)
    {
        JsonWriter json(pretty);
        write_report(json, report);
        return json.str();
    }

    std::string render_json_document(const std::vector<Report>& reports, bool pretty)
    {
        if (reports.size() == 1)
        {
            return render_json(reports.front(), pretty);
        }
        JsonWriter json(pretty);
        json.begin_array();
        for (const auto& report : reports)
        {
            write_report(json, report);
        }
        json.end_array();
        return json.str();
    }
}
