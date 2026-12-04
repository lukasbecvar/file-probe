// Test runner. Usage: file-probe-tests [-l] [filter...]
//   -l        list tests
//   filter    run only tests whose name or file contains one of the filters
#include <algorithm>
#include <chrono>
#include <csignal>
#include "framework.hpp"

namespace {
    const char* g_running = "";

    void on_alarm(int) {
        // A hanging test (e.g. blocking on a FIFO) must not stall CI forever.
        const char message[] = "\n  TIMEOUT: test did not finish within 60 s: ";
        (void)!write(STDERR_FILENO, message, sizeof(message) - 1);
        (void)!write(STDERR_FILENO, g_running, std::strlen(g_running));
        (void)!write(STDERR_FILENO, "\n", 1);
        _exit(3);
    }

    std::string short_file(const std::string& path) {
        const auto slash = path.find_last_of('/');
        return slash == std::string::npos ? path : path.substr(slash + 1);
    }
}

int main(int argc, char* argv[]) {
    std::vector<std::string> filters;
    bool list_only = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-l" || arg == "--list") list_only = true;
        else filters.push_back(arg);
    }

    auto selected = [&](const test::TestCase& tc) {
        if (filters.empty()) return true;
        for (const auto& filter : filters) {
            if (tc.name.find(filter) != std::string::npos || short_file(tc.file).find(filter) != std::string::npos) return true;
        }
        return false;
    };

    auto& tests = test::registry();
    std::stable_sort(tests.begin(), tests.end(), [](const auto& a, const auto& b) { return short_file(a.file) < short_file(b.file); });

    if (list_only) {
        for (const auto& tc : tests) {
            if (selected(tc)) std::cout << short_file(tc.file) << "  " << tc.name << "\n";
        }
        return 0;
    }

    std::cout << std::unitbuf;  // keep stdout and stderr (failure details) in order when piped
    std::signal(SIGALRM, on_alarm);
    std::signal(SIGPIPE, SIG_IGN);

    const auto start = std::chrono::steady_clock::now();
    int run = 0;
    int failed_tests = 0;
    std::string current_file;

    for (const auto& tc : tests) {
        if (!selected(tc)) continue;
        if (short_file(tc.file) != current_file) {
            current_file = short_file(tc.file);
            std::cout << current_file << "\n";
        }
        const int before = test::failures;
        test::current_skipped = false;
        g_running = tc.name.c_str();
        alarm(60);
        tc.fn();
        alarm(0);
        ++run;
        if (test::current_skipped) {
            ++test::skipped;
            std::cout << "  skip  " << tc.name << "\n";
        } else if (test::failures == before) {
            std::cout << "  ok    " << tc.name << "\n";
        } else {
            ++failed_tests;
            std::cout << "  FAIL  " << tc.name << "\n";
        }
    }

    std::error_code ec;
    std::filesystem::remove_all(test::temp_dir(), ec);

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    std::cout << "\n" << run << " tests, " << test::checks << " checks, " << test::failures << " failures";
    if (test::skipped > 0) std::cout << ", " << test::skipped << " skipped";
    std::cout << " (" << ms << " ms)\n";
    return failed_tests == 0 && test::failures == 0 ? 0 : 1;
}
