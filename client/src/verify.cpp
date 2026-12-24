#include "verify.hpp"

#include "compile.hpp"

#include <fstream>

namespace fs = std::filesystem;

bool writeCode(const fs::path &file, const std::string &code) {
    std::ofstream out(file, std::ios::binary);
    out << code;
    out.close();
    return static_cast<bool>(out);
}

fs::path saveFixedCode(const std::string &source_file, const std::string &code) {
    fs::path source(source_file);
    for (int number = 1; number <= 1000; number++) {
        std::string ending = number == 1 ? "_fixed" : "_fixed" + std::to_string(number);
        fs::path target = source;
        target.replace_filename(source.stem().string() + ending + source.extension().string());

        std::error_code problem;
        if (fs::exists(target, problem)) {
            continue; // it can be an earlier fix that the user has changed
        }
        return writeCode(target, code) ? target : fs::path();
    }
    return fs::path();
}

FixCheck checkFix(const fs::path &fixed_file, const fs::path &work_dir,
                  const std::string &input_file, int timeout_seconds) {
    FixCheck check;
    std::string source = fixed_file.string();
    CompileResult build = compileProgram(source, work_dir, defaultCompiler(source));
    check.compiler_output = build.output;
    if (build.status == CompileStatus::CompileError) {
        check.result = VerifyResult::DoesNotCompile;
        return check;
    }
    if (build.status != CompileStatus::Ok) {
        check.error = build.compiler + " could not build the fixed program.";
        return check;
    }

    // Always in the debugger, like the first run. Some bugs only crash now and then without it.
    check.run = runInDebugger(build.executable, input_file, timeout_seconds);
    switch (check.run.status) {
    case RunStatus::Exited:
        check.result = VerifyResult::Fixed;
        break;
    case RunStatus::Crashed:
        check.result = VerifyResult::StillCrashes;
        break;
    case RunStatus::TimedOut:
        check.result = VerifyResult::TimedOut;
        break;
    default:
        check.error = "could not run the fixed program. " + check.run.error;
        break;
    }
    return check;
}
