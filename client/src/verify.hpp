#pragma once

#include "display.hpp"
#include "run.hpp"

#include <filesystem>
#include <string>

// Saves the corrected code next to the source file: buggy.c gives buggy_fixed.c.
// It never overwrites a file. If that name is taken, it uses buggy_fixed2.c, and so on.
// Returns the new file, or an empty path if it could not be saved.
std::filesystem::path saveFixedCode(const std::string &source_file, const std::string &code);

// Replaces the text of a file that saveFixedCode made. Returns false if that failed.
bool writeCode(const std::filesystem::path &file, const std::string &code);

struct FixCheck {
    VerifyResult result = VerifyResult::Fixed;
    std::string compiler_output; // the errors, or the warnings when it compiled
    RunResult run;               // what happened when it ran, only set when it compiled
    std::string error;           // set when the check itself failed. Then result means nothing.
};

// Compiles the fixed program into work_dir and runs it like the original.
// "Fixed" means that it did not crash. It does not mean that its answers are right.
FixCheck checkFix(const std::filesystem::path &fixed_file, const std::filesystem::path &work_dir,
                  const std::string &input_file, int timeout_seconds);
