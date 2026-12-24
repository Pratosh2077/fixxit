#pragma once

#include "display.hpp"

#include <filesystem>
#include <string>

enum class RunStatus {
    Crashed,    // a signal such as SIGSEGV stopped it
    Exited,     // it ended by itself
    TimedOut,   // it was still running at the time limit
    NoDebugger, // the debugger is not installed
    Failed,     // the debugger could not run it (see error)
};

struct RunResult {
    RunStatus status = RunStatus::Failed;
    CrashSummary crash; // why and where it crashed, only set when status is Crashed
    std::string report; // the collector's whole report (JSON text), only set when Crashed
    int exit_code = -1; // only set when status is Exited
    std::string output; // what the program printed
    std::string error;  // only set when status is Failed
};

enum class Debugger { Gdb, Lldb };

// LLDB on macOS, because GDB does not work on Apple Silicon. GDB everywhere else.
Debugger defaultDebugger();

// Runs the program in the debugger with the crash collector, and reads the collector's report.
// input_file is the program's keyboard input, empty means no input.
// The script, the report and GDB's own messages are saved in files next to the program.
RunResult runInDebugger(const std::filesystem::path &program, const std::string &input_file,
                        int timeout_seconds, Debugger debugger = defaultDebugger());

// Fills status, crash, report and exit_code from the text of a crash report (see docs/API.md).
// Sets error instead if the text is not a valid report.
void readReport(const std::string &text, RunResult &result);
