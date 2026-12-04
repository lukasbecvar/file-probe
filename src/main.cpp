#include <cstdlib>
#include <iostream>
#include <unistd.h>
#include "file_probe/cli.hpp"
#include "file_probe/utils.hpp"
#include "file_probe/render.hpp"
#include "file_probe/collector.hpp"

namespace
{
    bool use_color(file_probe::ColorMode mode)
    {
        switch (mode)
        {
            case file_probe::ColorMode::Always: return true;
            case file_probe::ColorMode::Never: return false;
            case file_probe::ColorMode::Auto:
            default:
            {
                const char* no_color = std::getenv("NO_COLOR");
                if (no_color && *no_color) return false;
                const char* term = std::getenv("TERM");
                if (term && std::string(term) == "dumb") return false;
                return isatty(STDOUT_FILENO) == 1;
            }
        }
    }
}

int main(int argc, char* argv[])
{
    std::ios::sync_with_stdio(false);
    const std::string program_name = argc > 0 ? argv[0] : "file-probe";
    const auto options = file_probe::parse_cli(argc, argv);

    if (!options.valid)
    {
        if (options.json_output)
        {
            std::cout << "{\"error\":" << file_probe::json_string(options.error_message) << "}\n";
        }
        else
        {
            const bool color = isatty(STDERR_FILENO) == 1 && !std::getenv("NO_COLOR");
            std::cerr << (color ? "\033[1;31m" : "") << "Error: " << options.error_message << (color ? "\033[0m" : "") << "\n" << "Usage: " << program_name << " [options] <path>...\n" << "Try '" << program_name << " --help' for more information.\n";
        }
        return 2;
    }

    if (options.show_help)
    {
        file_probe::print_help(std::cout, program_name);
        return 0;
    }
    if (options.show_version)
    {
        file_probe::print_version(std::cout);
        return 0;
    }

    const bool color = use_color(options.color);
    int exit_code = 0;
    std::vector<file_probe::Report> reports;

    for (std::size_t i = 0; i < options.paths.size(); ++i)
    {
        file_probe::Report report = file_probe::collect_report(options.paths[i], options);
        if (report.error || (report.verify_ok && !*report.verify_ok))
        {
            exit_code = 1;
        }

        if (options.json_output)
        {
            reports.push_back(std::move(report));
        }
        else
        {
            if (i > 0)
            {
                std::cout << "\n";
            }
            file_probe::render_text(report.error ? std::cerr : std::cout, report, report.error ? (isatty(STDERR_FILENO) == 1 && color) : color);
            std::cout.flush();
        }
    }

    if (options.json_output)
    {
        std::cout << file_probe::render_json_document(reports, options.json_pretty) << "\n";
    }
    return exit_code;
}
