#pragma once
#include <ostream>
#include <string>
#include <vector>
#include "file_probe/types.hpp"

namespace file_probe
{
    void render_text(std::ostream& out, const Report& report, bool color);
    std::string render_json(const Report& report, bool pretty);
    std::string render_json_document(const std::vector<Report>& reports, bool pretty);
}
