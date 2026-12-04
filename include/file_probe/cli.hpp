#pragma once
#include <ostream>
#include <string>
#include "file_probe/types.hpp"

#ifndef FILE_PROBE_VERSION
#define FILE_PROBE_VERSION "2.0.0"
#endif

namespace file_probe
{
    void print_help(std::ostream& out, const std::string& program_name);
    void print_version(std::ostream& out);
    Options parse_cli(int argc, char* argv[]);
}
