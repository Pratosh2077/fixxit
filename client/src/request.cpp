#include "request.hpp"

#include <nlohmann/json.hpp>

#include <cctype>
#include <filesystem>

namespace fs = std::filesystem;
using nlohmann::json;

// The server refuses a longer source file.
static const size_t MAX_SOURCE_BYTES = 50 * 1024;

// Warnings can be very long. The first ones are the most useful, so we keep those.
static const size_t MAX_COMPILER_BYTES = 10 * 1024;

static std::string platformName() {
#if defined(__APPLE__)
    return "macos";
#else
    return "linux";
#endif
}

// The compiler repeats the folder the user typed, which can contain their name, such as
// /home/asha/buggy.c. It does the same for the user's own header files, such as
// /home/asha/list.h. The server only needs "buggy.c" and "list.h".
static std::string hideFolder(const std::string &text, const std::string &source_file) {
    size_t name_length = fs::path(source_file).filename().string().size();
    std::string folder = source_file.substr(0, source_file.size() - name_length);
    if (folder.empty() || folder == "/") {
        return text; // there is no folder name in it
    }
    std::string result;
    size_t start = 0;
    size_t found = text.find(folder);
    while (found != std::string::npos) {
        // The folder "a/" is not in "data/list.h", so a path must begin here.
        char before = found == 0 ? ' ' : text[found - 1];
        bool path_begins = !std::isalnum(static_cast<unsigned char>(before)) &&
                           std::string("/._-").find(before) == std::string::npos;
        result += text.substr(start, found - start);
        if (!path_begins) {
            result += folder;
        }
        start = found + folder.size();
        found = text.find(folder, start);
    }
    return result + text.substr(start);
}

// Cuts a long text after the last whole line that fits.
static std::string shorten(const std::string &text, size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return text;
    }
    size_t line_end = text.rfind('\n', max_bytes - 1);
    size_t keep = line_end == std::string::npos ? max_bytes : line_end + 1;
    return text.substr(0, keep) + "... (cut)";
}

RequestResult buildRequest(const RequestInput &input) {
    RequestResult result;
    if (input.source.size() > MAX_SOURCE_BYTES) {
        result.error = "the source file is too big. Fixit can send at most 50 KB.";
        return result;
    }
    if (input.previous_code.size() > MAX_SOURCE_BYTES) {
        result.error = "the AI's fix is too big to send back.";
        return result;
    }
    // "false" means: do not throw an exception when the text is not JSON.
    json report = json::parse(input.crash_report, nullptr, false);
    if (!report.is_object() || !report.contains("signal") || !report["signal"].is_string()) {
        result.error = "there is no crash to send.";
        return result;
    }

    json request;
    request["language"] = fs::path(input.source_file).extension() == ".c" ? "c" : "cpp";
    request["source"] = input.source;
    request["crash_report"] = report;
    bool retry = !input.problem.empty();
    std::string compiled_file = retry ? input.previous_file : input.source_file;
    request["compiler_output"] =
        shorten(hideFolder(input.compiler_output, compiled_file), MAX_COMPILER_BYTES);
    if (retry) {
        request["mode"] = "retry";
        request["problem"] = input.problem;
        request["previous_code"] = input.previous_code;
        request["attempt"] = input.attempt;
    } else {
        request["mode"] = input.hint ? "hint" : "fix";
    }
    request["platform"] = platformName();
    request["client_version"] = input.client_version;

    // JSON must be UTF-8. "replace" puts a � where the user's file has other bytes,
    // instead of throwing an exception. -1 means: everything on one line.
    result.body = request.dump(-1, ' ', false, json::error_handler_t::replace);
    return result;
}
