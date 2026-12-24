#include "compile.hpp"

#include "process.hpp"

#include <random>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;

TempDir::TempDir() {
    std::random_device random;
    // create_directory returns false if the name is already taken, so try a few names.
    for (int attempt = 0; attempt < 10; attempt++) {
        fs::path candidate = fs::temp_directory_path() / ("fixit-" + std::to_string(random()));
        if (fs::create_directory(candidate)) {
            path_ = candidate;
            // Only this user may look inside, because it holds their code.
            fs::permissions(path_, fs::perms::owner_all);
            return;
        }
    }
    throw std::runtime_error("could not create a temporary folder");
}

TempDir::~TempDir() {
    std::error_code ignored;
    fs::remove_all(path_, ignored);
}

static bool isCFile(const std::string &source_file) {
    return fs::path(source_file).extension() == ".c";
}

std::string defaultCompiler(const std::string &source_file) {
#ifdef __APPLE__
    return isCFile(source_file) ? "clang" : "clang++";
#else
    return isCFile(source_file) ? "gcc" : "g++";
#endif
}

CompileResult compileProgram(const std::string &source_file, const fs::path &out_dir,
                             const std::string &compiler, int timeout_seconds) {
    CompileResult result;
    result.compiler = compiler;

    fs::path executable = out_dir / "program";

    // -g -O0 -fno-omit-frame-pointer let the debugger show exact lines and variables.
    std::vector<std::string> command = {compiler, "-g", "-O0", "-fno-omit-frame-pointer", "-Wall",
                                        "-Wextra"};
    if (!isCFile(source_file)) {
        command.push_back("-std=c++17");
    }
    // -lm (the math library) has to come after the source file.
    command.insert(command.end(), {source_file, "-o", executable.string(), "-lm"});

    ProcessResult run = runProcess(command, "", timeout_seconds);
    result.output = run.output;

    switch (run.status) {
    case ProcessStatus::Finished:
        if (run.exit_code == 0) {
            result.status = CompileStatus::Ok;
            result.executable = executable;
        } else {
            result.status = CompileStatus::CompileError;
        }
        break;
    case ProcessStatus::NotFound:
        result.status = CompileStatus::NoCompiler;
        break;
    case ProcessStatus::TimedOut:
        result.status = CompileStatus::TimedOut;
        break;
    case ProcessStatus::Failed:
        result.status = CompileStatus::Failed;
        result.output = run.error;
        break;
    }
    return result;
}
