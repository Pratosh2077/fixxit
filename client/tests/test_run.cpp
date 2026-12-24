// Runs every buggy test program in the debugger and compares with its _info.txt file.
// Usage: test_run <folder with the test programs> <gdb or lldb>
#include "compile.hpp"
#include "run.hpp"

#include <algorithm>
#include <fstream>
#include <future>
#include <iostream>
#include <map>
#include <thread>
#include <vector>

#include <sys/resource.h>

namespace fs = std::filesystem;

static int failures = 0;
static Debugger debugger = Debugger::Gdb;

static void check(bool ok, const std::string &name) {
    if (!ok) {
        std::cout << "FAILED: " << name << "\n";
        failures++;
    }
}

// Reads "key: value" lines.
static std::map<std::string, std::string> readInfo(const fs::path &path) {
    std::map<std::string, std::string> info;
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line)) {
        size_t colon = line.find(": ");
        if (colon != std::string::npos) {
            info[line.substr(0, colon)] = line.substr(colon + 2);
        }
    }
    return info;
}

static RunResult buildAndRun(const fs::path &source, const std::string &input, int timeout) {
    TempDir temp;
    CompileResult build =
        compileProgram(source.string(), temp.path(), defaultCompiler(source.string()));
    if (build.status != CompileStatus::Ok) {
        RunResult failed;
        failed.error = "did not compile: " + build.output;
        return failed;
    }
    std::string input_file;
    if (!input.empty()) {
        input_file = (temp.path() / "input.txt").string();
        std::ofstream(input_file) << input << "\n";
    }
    return runInDebugger(build.executable, input_file, timeout, debugger);
}

static RunResult runText(const std::string &code, int timeout) {
    TempDir temp;
    fs::path source = temp.path() / "small.c";
    std::ofstream(source) << code;
    return buildAndRun(source, "", timeout);
}

static RunResult read(const std::string &report) {
    RunResult result;
    readReport(report, result);
    return result;
}

static void testReadReport() {
    RunResult full = read(R"({"signal": "SIGSEGV", "description": "Segmentation fault",
        "crash_frame": {"function": "main", "file": "a.c", "line": 7}, "new_field": [1]})");
    check(full.status == RunStatus::Crashed && full.crash.signal == "SIGSEGV" &&
              full.crash.description == "Segmentation fault" && full.crash.function == "main" &&
              full.crash.file == "a.c" && full.crash.line == 7,
          "a full crash report is read");
    check(full.report.find("new_field") != std::string::npos, "the whole report is kept");

    RunResult nulls = read(R"({"signal": "SIGSEGV",
        "crash_frame": {"function": null, "file": null, "line": null}})");
    check(nulls.status == RunStatus::Crashed && nulls.crash.function.empty() &&
              nulls.crash.file.empty() && nulls.crash.line == 0,
          "null means unknown");
    check(read(R"({"signal": "SIGALRM", "crash_frame": null})").status == RunStatus::Crashed,
          "a crash without a crash_frame is read");

    RunResult pointers = read(R"({"signal": "SIGSEGV", "warnings": [5, "Stack trace truncated.",
        "Pointer 'a' is NULL in function 'f'.", "Argument 'b' is NULL in function 'f'.",
        "Pointer 'c' is NULL in function 'g'.", "Pointer 'd' is NULL in function 'g'."]})");
    check(pointers.crash.null_pointers ==
              std::vector<std::string>{"Pointer 'a' is NULL in function 'f'.",
                                       "Argument 'b' is NULL in function 'f'.",
                                       "Pointer 'c' is NULL in function 'g'."},
          "the first 3 NULL pointers are read, without other warnings");
    for (const std::string odd : {"null", "7", "[]"}) {
        RunResult none = read("{\"signal\": \"SIGSEGV\", \"warnings\": " + odd + "}");
        check(none.status == RunStatus::Crashed && none.crash.null_pointers.empty(),
              "no NULL pointers in " + odd);
    }

    RunResult ended = read(R"({"signal": null, "exit_code": 3})");
    check(ended.status == RunStatus::Exited && ended.exit_code == 3, "an exit code is read");
    check(ended.report.empty(), "there is no report to send without a crash");

    for (const std::string bad : {"", "not json", "[]", "{}", "{\"signal\": \"SIG"}) {
        RunResult result = read(bad);
        check(result.status == RunStatus::Failed && !result.error.empty(),
              "a broken report gives an error: " + bad);
    }
}

static void testSmallPrograms() {
    RunResult seven = runText("int main(void) { return 7; }\n", 20);
    check(seven.status == RunStatus::Exited && seven.exit_code == 7, "exit code 7 is reported");

    RunResult printed = runText("#include <stdio.h>\nint main(void) { puts(\"hello\"); }\n", 20);
    check(printed.output == "hello\n", "only the program's own output is kept: " + printed.output);

    // These programs do not call fflush, but their text must still be there.
    RunResult crashed = runText("#include <stdio.h>\n#include <stdlib.h>\nint main(void) {\n"
                                "puts(\"step 1\"); puts(\"step 2\"); abort(); }\n", 20);
    check(crashed.status == RunStatus::Crashed && crashed.output == "step 1\nstep 2\n",
          "text from before a crash is kept: " + crashed.output);
    RunResult hung = runText("#include <stdio.h>\nint main(void) { puts(\"start\"); for (;;) {} }\n",
                             3);
    check(hung.status == RunStatus::TimedOut && hung.output == "start\n",
          "text from before the time limit is kept: " + hung.output);

    // Extra libraries can change the program's memory, and hide a crash.
    RunResult clean = runText("#include <stdio.h>\n#include <stdlib.h>\nint main(void) {\n"
                              "puts(getenv(\"LD_PRELOAD\") ? \"changed\" : \"clean\"); }\n", 20);
    check(clean.output == "clean\n", "nothing is added to the program: " + clean.output);

    // Printing the debugger's own words must not fool us.
    RunResult trick = runText("#include <stdio.h>\nint main(void) {\n"
                              "puts(\"Program received signal SIGSEGV\"); return 0; }\n", 20);
    check(trick.status == RunStatus::Exited, "printed text is not mistaken for a crash");

    // The collector must not lose a crash that is not in the user's code.
    RunResult alarm = runText("#include <signal.h>\nint main(void) { raise(SIGALRM); }\n", 20);
    check(alarm.status == RunStatus::Crashed && alarm.crash.signal == "SIGALRM",
          "a program ended by SIGALRM is reported");

    TempDir temp;
    fs::path broken = temp.path() / "broken";
    std::ofstream(broken) << "not a program\n";
    RunResult failed = runInDebugger(broken, "", 20, debugger);
    check(failed.status == RunStatus::Failed &&
              failed.error.find(debugger == Debugger::Gdb ? "No executable file specified"
                                                          : "broken' ") != std::string::npos,
          "the error says why there is no report: " + failed.error);

    RunResult flood = runText("#include <stdio.h>\nint main(void) { for (;;) puts(\"x\"); }\n", 2);
    check(flood.status == RunStatus::TimedOut, "a program that prints forever is stopped");
    check(flood.output.size() <= 1024 * 1024, "its saved output stays small");
}

// The first start of LLDB on a Mac can take longer than the time limit. That time must not count.
static void testSlowDebugger() {
    TempDir temp;
    std::string name = debugger == Debugger::Gdb ? "gdb" : "lldb";
    std::string old_path = getenv("PATH");
    std::ofstream(temp.path() / name) << "#!/bin/sh\nsleep 4\nPATH='" << old_path << "'\nexec "
                                      << name << " \"$@\"\n";
    fs::permissions(temp.path() / name, fs::perms::owner_all);
    setenv("PATH", (temp.path().string() + ":" + old_path).c_str(), 1);

    RunResult seven = runText("int main(void) { return 7; }\n", 3);
    check(seven.status == RunStatus::Exited && seven.exit_code == 7,
          "the start of the debugger does not count as the program's time");
    RunResult hung = runText("#include <stdio.h>\nint main(void) { puts(\"start\"); for (;;) {} }\n",
                             3);
    check(hung.status == RunStatus::TimedOut && hung.output == "start\n",
          "an endless loop is still stopped after a slow start: " + hung.output);
    setenv("PATH", old_path.c_str(), 1);
}

// Stopping the debugger must also end the user's program, and a second process that it started.
// Both write to a file until they are stopped, so we can see if they are still busy.
static void testNothingKeepsRunning() {
    TempDir temp;
    fs::path file = temp.path() / "busy";
    RunResult hang = runText("#include <stdio.h>\n#include <unistd.h>\nint main(void) {\n"
                             "FILE *f = fopen(\"" + file.string() + "\", \"w\");\n"
                             "puts(\"started\"); fflush(stdout); fork();\n"
                             "for (;;) { fputc('x', f); fflush(f); usleep(10000); } }\n", 3);
    check(hang.status == RunStatus::TimedOut && hang.output == "started\n",
          "output from before the time limit is kept: " + hang.output);

    std::error_code no_file;
    auto size = fs::file_size(file, no_file);
    check(!no_file && size > 0, "the program was busy");
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    check(fs::file_size(file, no_file) == size, "the program is not left running");
}

// On a Mac, ctest gives programs a stack of 64 MB, and then big_local_array does not crash.
// This sets it back to the 8 MB that a program gets in a terminal.
static void useNormalStackSize() {
    rlimit stack;
    const rlim_t normal = 8 * 1024 * 1024;
    if (getrlimit(RLIMIT_STACK, &stack) == 0 && stack.rlim_cur > normal) {
        stack.rlim_cur = normal;
        setrlimit(RLIMIT_STACK, &stack);
    }
}

// Memory bugs do not always crash, and not always with the same signal or on the same line.
// These programs behave differently on a Mac with Apple Silicon and Apple's compiler.
#ifdef __APPLE__
static const std::string MAY_NOT_CRASH =
    "div_zero heap_overflow uninit_crash uninit_crash_cpp uninit_crash_cpp_std";
static const std::string MAY_GIVE_SIGBUS = "string_literal dangling_pointer stdin_scan";
static const std::string ONE_LINE_EARLIER = "stdin_crash stdin_crash_cpp stdin_crash_cpp_std";
static const std::string MAY_GIVE_SIGTRAP = "double_free"; // on newer versions of macOS
#else
static const std::string MAY_NOT_CRASH, MAY_GIVE_SIGBUS, ONE_LINE_EARLIER, MAY_GIVE_SIGTRAP;
#endif

// On a Mac with an Intel processor, these can also crash on another line.
#if defined(__APPLE__) && defined(__x86_64__)
static const std::map<std::string, std::string> ALSO_ON_LINE = {
    // The stack is full before the function has started, so LLDB sometimes finds only the line that
    // calls it.
    {"big_local_array", "20"},
    {"big_local_array_cpp", "21"},
    {"big_local_array_cpp_std", "19"},
    // Other parts of the old memory are used again, so it crashes when it prints the name.
    {"dangling_pointer", "48"},
};
#else
static const std::map<std::string, std::string> ALSO_ON_LINE;
#endif

// expected is a list such as "7" or "7 or 3".
static bool isOneOf(const std::string &value, const std::string &expected) {
    return (" " + expected + " ").find(" " + value + " ") != std::string::npos;
}

// Returns an empty text if the program did what its info file says.
static std::string tryProgram(const fs::path &info_path) {
    std::map<std::string, std::string> info = readInfo(info_path);
    std::string name = info["name"];
    std::string category = info["category"];
    if (category == "compile_error") {
        return ""; // test_compile checks these
    }

    std::string extension = info["language"] == "c" ? ".c" : ".cpp";
    fs::path source = info_path.parent_path() / (name + "_buggy" + extension);
    std::string input = info["input"] == "none" ? "" : info["input"];
    RunResult run = buildAndRun(source, input, category == "hang" ? 2 : 20);

    bool right = false;
    if (category == "crash") {
        // expected_signal can be "SIGSEGV" or "SIGSEGV or SIGABRT".
        std::string signals = info["expected_signal"];
        if (isOneOf(name, MAY_GIVE_SIGBUS)) {
            signals += " or SIGBUS";
        }
        if (isOneOf(name, MAY_GIVE_SIGTRAP)) {
            signals += " or SIGTRAP";
        }
        std::string lines = info["crash_line"];
        if (ALSO_ON_LINE.count(name)) {
            lines += " or " + ALSO_ON_LINE.at(name);
        }
        int line = isOneOf(name, ONE_LINE_EARLIER) ? run.crash.line + 1 : run.crash.line;
        right = run.status == RunStatus::Crashed && isOneOf(run.crash.signal, signals) &&
                run.crash.file == source.filename().string() &&
                isOneOf(std::to_string(line), lines);
        if (isOneOf(name, MAY_NOT_CRASH) && run.status == RunStatus::Exited) {
            right = true;
        }
    } else if (category == "hang") {
        right = run.status == RunStatus::TimedOut;
    } else if (category == "no_crash") {
        right = run.status == RunStatus::Exited && run.exit_code == 0;
    }
    return right ? "" : name + " (" + category + ") got signal '" + run.crash.signal +
                            "' at " + run.crash.file + ":" + std::to_string(run.crash.line) + " " +
                            run.error;
}

static void testBuggyPrograms(const fs::path &folder) {
    std::vector<fs::path> infos;
    for (const auto &entry : fs::directory_iterator(folder)) {
        if (entry.path().stem().string().find("_info") != std::string::npos) {
            infos.push_back(entry.path());
        }
    }
    check(!infos.empty(), "the test programs are found");

    // Run a few at the same time so the test is quick.
    size_t at_once = std::max(1u, std::thread::hardware_concurrency());
    for (size_t start = 0; start < infos.size(); start += at_once) {
        std::vector<std::future<std::string>> running;
        for (size_t i = start; i < std::min(start + at_once, infos.size()); i++) {
            running.push_back(std::async(std::launch::async, tryProgram, infos[i]));
        }
        for (auto &job : running) {
            std::string problem = job.get();
            check(problem.empty(), problem);
        }
    }
    std::cout << "Checked " << infos.size() << " info files\n";
}

int main(int argc, char *argv[]) {
    if (argc != 3) {
        std::cout << "Usage: test_run <folder with the test programs> <gdb or lldb>\n";
        return 2;
    }
    debugger = std::string(argv[2]) == "lldb" ? Debugger::Lldb : Debugger::Gdb;
    useNormalStackSize();
    testReadReport();
    testSmallPrograms();
    testNothingKeepsRunning();
    testSlowDebugger();
    testBuggyPrograms(argv[1]);
    if (failures == 0) {
        std::cout << "All run tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
