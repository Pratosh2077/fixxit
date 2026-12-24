#include "run.hpp"

#include "collector_script.hpp"
#include "process.hpp"

#include <nlohmann/json.hpp>

#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
using nlohmann::json;

static std::string readFile(const fs::path &path) {
    std::ifstream file(path);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

// Returns the text stored under this key, or "" if it is missing or null.
static std::string getText(const json &object, const std::string &key) {
    auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>() : "";
}

// Returns the number stored under this key, or the fallback if it is missing or null.
static int getNumber(const json &object, const std::string &key, int fallback) {
    auto found = object.find(key);
    return found != object.end() && found->is_number_integer() ? found->get<int>() : fallback;
}

// The NULL pointers that the collector found, closest to the crash first. Its other warnings are
// about the report itself, so only the AI needs them. docs/API.md lists all the texts.
static std::vector<std::string> readNullPointers(const json &report) {
    const size_t MAX_SHOWN = 3;
    std::vector<std::string> found;
    auto warnings = report.find("warnings");
    if (warnings == report.end() || !warnings->is_array()) {
        return found;
    }
    for (const json &warning : *warnings) {
        std::string text = warning.is_string() ? warning.get<std::string>() : "";
        if (text.find("' is NULL in function '") != std::string::npos && found.size() < MAX_SHOWN) {
            found.push_back(text);
        }
    }
    return found;
}

void readReport(const std::string &text, RunResult &result) {
    result.status = RunStatus::Failed;
    // "false" means: do not throw an exception when the text is not JSON.
    json report = json::parse(text, nullptr, false);
    if (!report.is_object()) {
        result.error = "the crash report is not valid JSON";
        return;
    }

    std::string signal = getText(report, "signal");
    if (!signal.empty()) {
        result.status = RunStatus::Crashed;
        result.report = text;
        result.crash.signal = signal;
        result.crash.description = getText(report, "description");
        result.crash.null_pointers = readNullPointers(report);
        // crash_frame is null when the collector found none of the user's code.
        auto frame = report.find("crash_frame");
        if (frame != report.end() && frame->is_object()) {
            result.crash.function = getText(*frame, "function");
            result.crash.file = getText(*frame, "file");
            result.crash.line = getNumber(*frame, "line", 0);
        }
        return;
    }

    if (report.contains("exit_code") && report["exit_code"].is_number_integer()) {
        result.status = RunStatus::Exited;
        result.exit_code = getNumber(report, "exit_code", -1);
        return;
    }
    result.error = "the crash report has no signal and no exit code";
}

Debugger defaultDebugger() {
#ifdef __APPLE__
    return Debugger::Lldb;
#else
    return Debugger::Gdb;
#endif
}

// Each -ex is one GDB command, run in order. GDB's messages go to the log file, so they never
// get mixed up with what the program prints.
static std::vector<std::string> gdbCommand(const fs::path &program, const fs::path &script,
                                           const fs::path &log) {
    return {
        "gdb", "-batch", "-nx",
        "-ex", "set debuginfod enabled off",   // never go online for debug info
        "-ex", "set startup-with-shell off",   // start the program directly
        "-ex", "set logging file " + log.string(),
        "-ex", "set logging redirect on",
        "-ex", "set logging enabled on",
        "-x", script.string(),                 // runs the program and writes the report
        program.string(),
    };
}

static std::vector<std::string> lldbCommand(const fs::path &program, const fs::path &script) {
    return {
        "lldb", "--batch", "--no-lldbinit", "--source-quietly",
        "-o", "command script import \"" + script.string() + "\"", // runs the program
        program.string(),
    };
}

// LLDB has no log file. It prints one line of its own before the program starts, and the
// program's lines end in "\r\n". This gives back only what the program printed.
static std::string cleanLldbOutput(const std::string &output) {
    size_t start = 0;
    if (output.rfind("Current executable set to ", 0) == 0) {
        size_t line_end = output.find('\n');
        start = line_end == std::string::npos ? output.size() : line_end + 1;
    }
    std::string clean;
    for (size_t i = start; i < output.size(); i++) {
        bool before_new_line = i + 1 < output.size() && output[i + 1] == '\n';
        if (output[i] != '\r' || !before_new_line) {
            clean += output[i];
        }
    }
    return clean;
}

// Returns the path as a pattern for pgrep and pkill.
static std::string patternFor(const fs::path &program) {
    std::string pattern;
    for (char c : program.string()) {
        if (std::string(".+*?()[]{}|^$\\").find(c) != std::string::npos) {
            pattern += '\\'; // these have a special meaning for pgrep and pkill
        }
        pattern += c;
    }
    return pattern;
}

// Has the debugger started the user's program? The debugger's own command also contains the
// program's path, but only the program itself has it at the start. The debugger may use the real
// path when a folder is a link, such as /var on macOS.
static bool hasStarted(const fs::path &program) {
    std::string real_path = patternFor(fs::weakly_canonical(program));
    std::string pattern = "^(" + patternFor(program) + "|" + real_path + ")";
    ProcessResult search = runProcess({"pgrep", "-f", pattern}, "", 5);
    return search.status == ProcessStatus::NotFound || search.exit_code == 0;
}

// Ends the user's program if it is still running. When LLDB is stopped on macOS, it lets go of
// the program instead of ending it, and an endless loop would then run forever. This also ends
// other processes that the program started with fork.
static void endProgram(const fs::path &program) {
    // The program is in our own temporary folder, so nothing else has this path.
    runProcess({"pkill", "-KILL", "-f", patternFor(program)}, "", 5);
}

RunResult runInDebugger(const fs::path &program, const std::string &input_file,
                        int timeout_seconds, Debugger debugger) {
    RunResult result;
    bool use_gdb = debugger == Debugger::Gdb;
    fs::path folder = program.parent_path();
    fs::path log = folder / "gdb.log";
    fs::path script = folder / "fixit_collector.py";
    fs::path report = folder / "report.json";

    std::ofstream script_file(script);
    script_file << (use_gdb ? GDB_COLLECTOR : LLDB_COLLECTOR);
    script_file.close();
    if (!script_file) {
        result.error = "could not write " + script.string();
        return result;
    }

    // The collector saves its report where FIXIT_OUT says.
    // LLDB gives the program a terminal by itself. For GDB, we have to do it.
    ProcessResult run =
        runProcess(use_gdb ? gdbCommand(program, script, log) : lldbCommand(program, script),
                   input_file, timeout_seconds, {{"FIXIT_OUT", report.string()}}, use_gdb,
                   [&program] { return hasStarted(program); });
    result.output = use_gdb ? run.output : cleanLldbOutput(run.output);
    endProgram(program);

    if (run.status == ProcessStatus::NotFound) {
        result.status = RunStatus::NoDebugger;
        return result;
    }
    if (run.status == ProcessStatus::TimedOut) {
        result.status = RunStatus::TimedOut;
        return result;
    }
    if (run.status == ProcessStatus::Failed) {
        result.error = run.error;
        return result;
    }

    // The collector writes no report when something went wrong. The debugger's messages say why.
    if (!fs::exists(report)) {
        result.error = "no crash report was written.\n" + (use_gdb ? readFile(log) : result.output);
        if (!use_gdb) {
            result.output.clear(); // it is already in the error
        }
        return result;
    }
    readReport(readFile(report), result);
    return result;
}
