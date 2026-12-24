#pragma once

#include <filesystem>
#include <string>

// A private temporary folder that is deleted when this object goes away.
class TempDir {
public:
    TempDir();
    ~TempDir();
    TempDir(const TempDir &) = delete;
    TempDir &operator=(const TempDir &) = delete;

    const std::filesystem::path &path() const { return path_; }

private:
    std::filesystem::path path_;
};

enum class CompileStatus {
    Ok,           // the program was built
    CompileError, // the compiler found mistakes in the code
    NoCompiler,   // the compiler is not installed
    TimedOut,     // the compiler took too long
    Failed,       // the compiler could not be run for another reason
};

struct CompileResult {
    CompileStatus status = CompileStatus::Failed;
    std::string compiler;             // e.g. "gcc"
    std::string output;               // what the compiler printed: errors, or warnings when Ok
    std::filesystem::path executable; // only set when status is Ok
};

// The compiler Fixit uses for this file on this OS: gcc/g++, or clang/clang++ on macOS.
std::string defaultCompiler(const std::string &source_file);

// Builds source_file with debug info and puts the program in out_dir.
CompileResult compileProgram(const std::string &source_file, const std::filesystem::path &out_dir,
                             const std::string &compiler, int timeout_seconds = 60);
