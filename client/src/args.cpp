#include "args.hpp"

#include <filesystem>

static const int MAX_TIMEOUT_SECONDS = 3600;

// Turns "15" into 15. Returns -1 if text is not a whole number from 1 to the maximum.
static int parseTimeout(const std::string &text) {
    if (text.empty() || text.size() > 4) {
        return -1;
    }
    for (char c : text) {
        if (c < '0' || c > '9') {
            return -1;
        }
    }
    int seconds = std::stoi(text);
    if (seconds < 1 || seconds > MAX_TIMEOUT_SECONDS) {
        return -1;
    }
    return seconds;
}

bool isSupportedSource(const std::string &path) {
    std::string ext = std::filesystem::path(path).extension().string();
    return ext == ".c" || ext == ".cpp" || ext == ".cc" || ext == ".cxx";
}

ParseResult parseArgs(const std::vector<std::string> &args) {
    ParseResult result;
    Options &opt = result.options;

    for (size_t i = 0; i < args.size(); i++) {
        const std::string &arg = args[i];

        if (arg == "--version") {
            opt.show_version = true;
        } else if (arg == "--help" || arg == "-h") {
            opt.show_help = true;
        } else if (arg == "--hint") {
            opt.hint = true;
        } else if (arg == "--no-color") {
            opt.no_color = true;
        } else if (arg == "--yes") {
            opt.yes = true;
        } else if (arg == "--input" || arg == "--server" || arg == "--timeout") {
            // These options need a value right after them.
            if (i + 1 >= args.size() || args[i + 1].rfind("--", 0) == 0) {
                result.error = arg + " needs a value after it";
                return result;
            }
            i++;
            const std::string &value = args[i];
            if (arg == "--input") {
                opt.input_file = value;
            } else if (arg == "--server") {
                if (value.rfind("http://", 0) != 0 && value.rfind("https://", 0) != 0) {
                    result.error = "--server must start with http:// or https://";
                    return result;
                }
                opt.server_url = value;
            } else {
                opt.timeout_seconds = parseTimeout(value);
                if (opt.timeout_seconds == -1) {
                    result.error = "--timeout must be a whole number of seconds from 1 to " +
                                   std::to_string(MAX_TIMEOUT_SECONDS);
                    return result;
                }
            }
        } else if (!arg.empty() && arg[0] == '-') {
            result.error = "unknown option: " + arg;
            return result;
        } else if (opt.source_file.empty()) {
            opt.source_file = arg;
        } else {
            result.error = "only one source file is allowed";
            return result;
        }
    }

    if (opt.show_version || opt.show_help) {
        return result;
    }
    if (opt.source_file.empty()) {
        result.error = "no source file given";
    } else if (!isSupportedSource(opt.source_file)) {
        result.error = "not a C or C++ file: " + opt.source_file;
    }
    return result;
}

std::string helpText() {
    return "Usage: fixit [options] <file.c | file.cpp>\n"
           "\n"
           "Options:\n"
           "  --input FILE       Give FILE to your program as keyboard input\n"
           "  --hint             Show a hint instead of the full fix\n"
           "  --timeout SECONDS  Stop your program after this long (default 10)\n"
           "  --server URL       Use a different Fixit server\n"
           "  --no-color         Print without colors\n"
           "  --yes              Send without asking first\n"
           "  --version          Show the Fixit version\n"
           "  --help             Show this help\n";
}
