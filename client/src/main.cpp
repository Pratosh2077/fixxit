#include "args.hpp"
#include "compile.hpp"
#include "consent.hpp"
#include "display.hpp"
#include "platform.hpp"
#include "request.hpp"
#include "run.hpp"
#include "server.hpp"
#include "verify.hpp"

#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

// Exit codes: 0 = ok, 1 = could not build, run, explain or fix the program, 2 = the user typed something wrong.
static int usageError(const std::string &message) {
    printError(std::cerr, message + "\nTry: fixit --help");
    return 2;
}

static std::string installHelp() {
#if defined(__APPLE__)
    return "Install it with: xcode-select --install";
#else
    return "Install it with: sudo apt install build-essential";
#endif
}

// Prints why the build failed. Returns the exit code.
static int reportBuildFailure(const CompileResult &build, const std::string &source_file) {
    switch (build.status) {
    case CompileStatus::CompileError:
        std::cerr << build.output;
        printError(std::cerr, source_file + " does not compile. Fix the errors above first.");
        break;
    case CompileStatus::NoCompiler:
        printError(std::cerr, build.compiler + " is not installed.\n" + installHelp());
        break;
    case CompileStatus::TimedOut:
        printError(std::cerr, build.compiler + " took too long, so it was stopped.");
        break;
    default:
        printError(std::cerr, "could not run " + build.compiler + ": " + build.output);
        break;
    }
    return 1;
}

static void printOutput(const std::string &heading, const std::string &output) {
    if (output.empty()) {
        return;
    }
    std::cout << heading << "\n" << output;
    if (output.back() != '\n') {
        std::cout << "\n";
    }
}

// Without --input the program gets no keyboard input, so it can look fine or wait forever.
static void printInputTip(const Options &opt) {
    if (opt.input_file.empty()) {
        std::cout << "If your program reads input, put it in a file and use --input FILE.\n";
    }
}

// Prints what happened when the program ran. Returns the exit code.
static int reportRun(const Options &opt, const RunResult &run) {
    printOutput("Your program printed:", run.output);
    switch (run.status) {
    case RunStatus::Crashed:
        std::cout << "\n";
        printCrashSummary(std::cout, run.crash);
        return 0;
    case RunStatus::Exited:
        std::cout << "Finished without crashing (exit code " << run.exit_code << ")\n";
        printInputTip(opt);
        return 0;
    case RunStatus::TimedOut:
        std::cout << "Stopped because it was still running at the time limit ("
                  << opt.timeout_seconds << "s)\n";
        printInputTip(opt);
        return 0;
    case RunStatus::NoDebugger:
#ifdef __APPLE__
        printError(std::cerr, "lldb is not installed.\nInstall it with: xcode-select --install");
#else
        printError(std::cerr, "gdb is not installed.\nInstall it with: sudo apt install gdb");
#endif
        return 1;
    default:
        printError(std::cerr, "could not run the program in the debugger: " + run.error);
        return 1;
    }
}

static std::string readFile(const std::string &path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

// If the AI's fix does not work, Fixit asks for a better one this many times.
static const int MAX_RETRIES = 2;

// Fixit's exit code after it tried the AI's fix. scripts/run_tests.sh reads these numbers,
// so do not change them. 1 means that something went wrong, 2 means wrong options.
static int exitCodeFor(VerifyResult result) {
    // No default case, so the compiler warns when a new VerifyResult is missing here.
    switch (result) {
    case VerifyResult::Fixed:
        return 0;
    case VerifyResult::StillCrashes:
        return 3;
    case VerifyResult::DoesNotCompile:
        return 4;
    case VerifyResult::TimedOut:
        return 5;
    }
    return 1;
}

// Compiles and runs the fixed program, and prints how that went.
static FixCheck tryFix(const Options &opt, const std::filesystem::path &fixed_file,
                       const std::filesystem::path &work_dir) {
    std::cout << "Checking the fixed program...\n" << std::flush;
    std::filesystem::create_directory(work_dir);
    FixCheck check = checkFix(fixed_file, work_dir, opt.input_file, opt.timeout_seconds);
    printOutput("The fixed program printed:", check.run.output);
    std::cout << "\n" << std::flush;
    if (!check.error.empty()) {
        printError(std::cerr, check.error);
        return check;
    }

    printVerify(std::cout, check.result);
    if (check.result == VerifyResult::StillCrashes) {
        printCrashSummary(std::cout, check.run.crash);
    } else if (check.result == VerifyResult::DoesNotCompile) {
        std::cout << check.compiler_output << "\n";
    }
    return check;
}

// Changes the request into a retry: it tells the AI what is wrong with its last fix.
static void addProblem(RequestInput &input, const FixCheck &check, const std::string &first_report,
                       const std::string &code, const std::filesystem::path &fixed_file, int attempt) {
    input.problem = "timeout";
    input.crash_report = first_report;
    if (check.result == VerifyResult::StillCrashes) {
        input.problem = "crash";
        input.crash_report = check.run.report; // it can be a different crash than the first one
    } else if (check.result == VerifyResult::DoesNotCompile) {
        input.problem = "compile";
    }
    input.compiler_output = check.compiler_output;
    input.previous_code = code;
    input.previous_file = fixed_file.string();
    input.attempt = attempt;
}

// Asks the server about the crash, prints its answer and tries the fix, until a fix works or
// there are no retries left. Returns the exit code.
static int explainCrash(const Options &opt, const CompileResult &build, const RunResult &run,
                        const std::filesystem::path &temp_dir) {
    RequestInput input;
    input.source_file = opt.source_file;
    input.source = readFile(opt.source_file);
    input.crash_report = run.report;
    input.compiler_output = build.output;
    input.hint = opt.hint;
    input.client_version = FIXIT_VERSION;

    std::string server = opt.server_url.empty() ? DEFAULT_SERVER_URL : opt.server_url;
    std::filesystem::path fixed_file;
    int exit_code = 1;
    for (int retry = 0; retry <= MAX_RETRIES; retry++) {
        RequestResult request = buildRequest(input);
        if (!request.error.empty()) {
            printError(std::cerr, request.error);
            return 1;
        }
        if (retry == 0) {
            if (!opt.yes && !mayWeSend(std::cin, std::cout, server, consentFile())) {
                std::cout << "Nothing was sent.\n";
                return 0;
            }
            std::cout << "Asking the AI. This can take a minute...\n\n" << std::flush;
        } else {
            std::cout << "Asking the AI for a better fix (retry " << retry << " of " << MAX_RETRIES
                      << ")...\n\n" << std::flush;
        }

        ServerResult result = askServer(server, request.body, opt.hint);
        if (!result.error.empty()) {
            printError(std::cerr, result.error);
            return 1;
        }
        const std::string &code = result.answer.corrected_code;
        if (opt.hint) {
            printHint(std::cout, result.answer.fix);
            return 0;
        }
        printExplanation(std::cout, result.answer.explanation);
        printFix(std::cout, result.answer.fix);

        // A retry replaces the fix that did not work, so there is only one new file per run.
        if (retry == 0) {
            fixed_file = saveFixedCode(opt.source_file, code);
        }
        if (fixed_file.empty() || (retry > 0 && !writeCode(fixed_file, code))) {
            printCode(std::cout, code); // so the answer is not lost
            printError(std::cerr, "could not save the fixed code next to " + opt.source_file);
            return 1;
        }
        printDiff(std::cout, input.source, code);
        std::cout << "Saved as " << fixed_file.string() << "\n";

        // Every try gets its own folder, which keeps the files of the runs apart.
        FixCheck check = tryFix(opt, fixed_file, temp_dir / ("fix" + std::to_string(retry)));
        if (!check.error.empty()) {
            return 1;
        }
        exit_code = exitCodeFor(check.result);
        if (check.result == VerifyResult::Fixed) {
            return exit_code;
        }
        addProblem(input, check, run.report, code, fixed_file, retry + 1);
    }
    std::cout << "Fixit could not fix this program. The last try is in " << fixed_file.string()
              << ", but it does not work yet.\n";
    return exit_code; // of the last try
}

int main(int argc, char *argv[]) {
    std::vector<std::string> args(argv + 1, argv + argc);
    ParseResult parsed = parseArgs(args);
    const Options &opt = parsed.options;

    bool color = initConsole();
    setDisplayOptions(color && !opt.no_color, supportsEmoji());

    if (!parsed.error.empty()) {
        return usageError(parsed.error);
    }
    if (opt.show_help) {
        std::cout << helpText();
        return 0;
    }
    if (opt.show_version) {
        std::cout << "fixit " << FIXIT_VERSION << "\n";
        return 0;
    }
    if (!std::filesystem::is_regular_file(opt.source_file)) {
        return usageError("file not found: " + opt.source_file);
    }
    if (!opt.input_file.empty() && !std::filesystem::is_regular_file(opt.input_file)) {
        return usageError("input file not found: " + opt.input_file);
    }

    try {
        TempDir temp_dir; // deleted automatically when we leave this block
        CompileResult build =
            compileProgram(opt.source_file, temp_dir.path(), defaultCompiler(opt.source_file));
        if (build.status != CompileStatus::Ok) {
            return reportBuildFailure(build, opt.source_file);
        }

        std::cout << "Compiled " << opt.source_file << " with " << build.compiler << "\n";
        if (!build.output.empty()) {
            std::cout << "Compiler warnings:\n" << build.output;
        }

        RunResult run = runInDebugger(build.executable, opt.input_file, opt.timeout_seconds);
        int exit_code = reportRun(opt, run);
        if (run.status == RunStatus::Crashed) {
            return explainCrash(opt, build, run, temp_dir.path());
        }
        return exit_code;
    } catch (const std::exception &error) {
        printError(std::cerr, error.what());
        return 1;
    }
    return 0;
}
