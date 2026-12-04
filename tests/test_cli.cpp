#include <cstdio>
#include <regex>
#include <sys/wait.h>
#include "framework.hpp"
#include "file_probe/cli.hpp"

using namespace file_probe;

namespace
{
    Options parse(std::vector<std::string> args)
    {
        static std::vector<std::string> storage;
        storage = std::move(args);
        storage.insert(storage.begin(), "file-probe");
        std::vector<char*> argv;
        for (auto& arg : storage) argv.push_back(arg.data());
        return parse_cli(static_cast<int>(argv.size()), argv.data());
    }

    struct RunResult
    {
        int exit_code = -1;
        std::string output;
    };

    std::string shell_quote(const std::string& value)
    {
        std::string out = "'";
        for (char c : value)
        {
            if (c == '\'') out += "'\\''";
            else out += c;
        }
        return out + "'";
    }

    RunResult run(const std::string& args)
    {
        RunResult result;
#ifdef FILE_PROBE_BINARY
        const std::string command = shell_quote(FILE_PROBE_BINARY) + " " + args + " 2>/dev/null";
        FILE* pipe = popen(command.c_str(), "r");
        if (!pipe) return result;
        char buffer[4096];
        std::size_t got = 0;
        while ((got = fread(buffer, 1, sizeof(buffer), pipe)) > 0) result.output.append(buffer, got);
        const int status = pclose(pipe);
        result.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#else
        (void)args;
#endif
        return result;
    }
}

TEST(cli_parsing_basics)
{
    auto basic = parse({"--json", "a", "b"});
    CHECK(basic.valid);
    CHECK(basic.json_output);
    CHECK(!basic.json_pretty);
    CHECK_EQ(basic.paths.size(), 2u);
    CHECK(!basic.extended);
    CHECK(basic.content_analysis);
    CHECK(parse({"--pretty", "x"}).json_output);
    CHECK(parse({"--pretty", "x"}).json_pretty);
    CHECK(parse({"-e", "x"}).extended);
    CHECK(parse({"--extended", "x"}).extended);
    CHECK(parse({"--extend", "x"}).extended);
    CHECK(!parse({"--no-content", "x"}).content_analysis);
    CHECK(parse({"-h"}).show_help);
    CHECK(parse({"-help"}).show_help);
    CHECK(parse({"--version"}).show_version);
    CHECK(parse({"-V"}).show_version);
}

TEST(cli_hash_options)
{
    auto hashes = parse({"--hash=md5,sha1", "x"});
    CHECK(hashes.valid && hashes.hashes.md5 && hashes.hashes.sha1 && !hashes.hashes.sha256);
    CHECK(hashes.hash_explicit);
    auto separate = parse({"--hash", "SHA-256", "x"});
    CHECK(separate.valid && separate.hashes.sha256 && !separate.hashes.md5);
    auto all = parse({"--hash=all", "x"});
    CHECK(all.hashes.md5 && all.hashes.sha1 && all.hashes.sha256);
    CHECK(!parse({"--hash=none", "x"}).hashes.any());
    auto none = parse({"--no-hash", "x"});
    CHECK(!none.hashes.any());
    CHECK(none.hash_explicit);
    CHECK(!parse({"x"}).hash_explicit);
    CHECK(!parse({"--hash=crc"}).valid);
    CHECK(!parse({"--hash="}).valid);
    CHECK(!parse({"--hash"}).valid);
}

TEST(cli_verify_option)
{
    auto verify = parse({"--verify", std::string(64, 'A'), "x"});
    CHECK(verify.valid);
    CHECK_EQ(verify.verify.value_or(""), std::string(64, 'a'));
    CHECK(!parse({"--verify=123", "x"}).valid);
    CHECK(!parse({"--verify"}).valid);
}

TEST(cli_numeric_options)
{
    auto top = parse({"-n", "10", "--max-depth=3", "x"});
    CHECK(top.valid);
    CHECK_EQ(top.top_count, 10u);
    CHECK(top.max_depth == std::optional<std::size_t>(3));
    CHECK_EQ(parse({"--top=0", "x"}).top_count, 0u);
    CHECK(!parse({"-n", "abc", "x"}).valid);
    CHECK(!parse({"-n", "-1", "x"}).valid);
    CHECK(!parse({"-d", "0", "x"}).valid);
    CHECK(!parse({"--top"}).valid);
}

TEST(cli_color_options)
{
    CHECK(parse({"x"}).color == ColorMode::Auto);
    CHECK(parse({"--no-color", "x"}).color == ColorMode::Never);
    CHECK(parse({"--color", "x"}).color == ColorMode::Always);
    CHECK(parse({"--color=never", "x"}).color == ColorMode::Never);
    CHECK(parse({"--colour=auto", "x"}).color == ColorMode::Auto);
    CHECK(!parse({"--color=rainbow", "x"}).valid);
}

TEST(cli_errors_and_literal_paths)
{
    CHECK(!parse({"--unknown", "x"}).valid);
    CHECK_CONTAINS(parse({"--unknown", "x"}).error_message, "--unknown");
    CHECK(!parse({}).valid);
    CHECK(!parse({"--json=yes", "x"}).valid);
    CHECK_EQ(parse({"--", "-weird-name"}).paths.front(), "-weird-name");
    CHECK_EQ(parse({"-"}).paths.front(), "-");
}

TEST(cli_help_and_version_text)
{
    std::ostringstream help;
    print_help(help, "file-probe");
    CHECK_CONTAINS(help.str(), "--extended");
    CHECK_CONTAINS(help.str(), "--verify");
    CHECK_CONTAINS(help.str(), "Exit status");
    std::ostringstream version;
    print_version(version);
    CHECK_CONTAINS(version.str(), FILE_PROBE_VERSION);
}

TEST(cli_man_page_documents_every_option)
{
#ifndef FILE_PROBE_MAN_PAGE
    SKIP("man page path not configured");
#else
    std::ifstream file(FILE_PROBE_MAN_PAGE);
    CHECK(file.good());
    std::string man((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    for (std::size_t pos = 0; (pos = man.find("\\-", pos)) != std::string::npos;) man.erase(pos, 1);
    CHECK_CONTAINS(man, ".TH FILE-PROBE 1");

    std::ostringstream help;
    print_help(help, "file-probe");
    std::istringstream lines(help.str());
    std::string line;
    int options = 0;
    const std::regex option_pattern(R"((^|[ ,])(--?[A-Za-z][A-Za-z-]*))");
    while (std::getline(lines, line))
    {
        const std::size_t start = line.find_first_not_of(' ');
        if (start == std::string::npos || start < 2 || line[start] != '-') continue;  // option lines only
        const std::string spec = line.substr(0, line.find("  ", start));
        for (std::sregex_iterator it(spec.begin(), spec.end(), option_pattern), end; it != end; ++it)
        {
            ++options;
            CHECK_CONTAINS(man, (*it)[2].str());
        }
    }
    CHECK(options >= 15);
    for (const char* section : {"NAME", "SYNOPSIS", "DESCRIPTION", "OPTIONS", "EXIT STATUS", "ENVIRONMENT", "EXAMPLES"})
    {
        CHECK_CONTAINS(man, std::string(".SH ") + section);
    }
#endif
}

TEST(cli_end_to_end_exit_codes)
{
#ifndef FILE_PROBE_BINARY
    SKIP("binary path not provided");
#else
    const auto file = test::write_file("e2e.txt", "abc");
    const std::string quoted = shell_quote(file.string());
    CHECK_EQ(run(quoted).exit_code, 0);
    CHECK_EQ(run("--help").exit_code, 0);
    CHECK_EQ(run("--version").exit_code, 0);
    CHECK_EQ(run(shell_quote((test::temp_dir() / "missing").string())).exit_code, 1);
    CHECK_EQ(run(quoted + " " + shell_quote((test::temp_dir() / "missing").string())).exit_code, 1);
    CHECK_EQ(run("--bogus").exit_code, 2);
    CHECK_EQ(run("").exit_code, 2);
    CHECK_EQ(run("--verify=" + std::string(64, '0') + " " + quoted).exit_code, 1);
    CHECK_EQ(run("--verify=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad " + quoted).exit_code, 0);
#endif
}

TEST(cli_end_to_end_output)
{
#ifndef FILE_PROBE_BINARY
    SKIP("binary path not provided");
#else
    const auto file = test::write_file("e2e-out.txt", "hello\n");
    const std::string quoted = shell_quote(file.string());
    const auto text = run(quoted);
    CHECK_CONTAINS(text.output, "General");
    CHECK(text.output.find("\033[") == std::string::npos);
    const auto colored = run("--color=always " + quoted);
    CHECK_CONTAINS(colored.output, "\033[");
    const auto json = run("--json " + quoted);
    CHECK(test::is_valid_json(json.output));
    CHECK_CONTAINS(json.output, "\"type\":\"Text\"");
    const auto many = run("--pretty -e " + quoted + " " + quoted);
    CHECK(test::is_valid_json(many.output));
    CHECK_EQ(many.output.front(), '[');
    const auto usage_error = run("--json --bogus");
    CHECK(test::is_valid_json(usage_error.output));
    CHECK_CONTAINS(usage_error.output, "\"error\"");
    const auto missing = run("--json " + shell_quote((test::temp_dir() / "missing").string()));
    CHECK(test::is_valid_json(missing.output));
    CHECK_CONTAINS(missing.output, "\"exists\":false");
#endif
}
