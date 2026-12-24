#pragma once

#include <ostream>
#include <string>
#include <vector>

// Turns colors and emoji on or off for all the print functions. Both start off.
void setDisplayOptions(bool color, bool emoji);

// Where and why the user's program crashed.
struct CrashSummary {
    std::string signal;       // "SIGSEGV"
    std::string description;  // "Segmentation fault"
    std::string function;     // empty if unknown
    std::string file;         // empty if unknown
    int line = 0;             // 0 if unknown
    std::vector<std::string> null_pointers; // "Pointer 'p' is NULL in function 'main'."
};

// Prints the crash in the same layout as the sections below. Unknown parts are left out.
void printCrashSummary(std::ostream &out, const CrashSummary &crash);

// Each function prints a heading, the text indented by two spaces, and one blank line.
void printExplanation(std::ostream &out, const std::string &explanation);
void printFix(std::ostream &out, const std::string &fix);
void printCode(std::ostream &out, const std::string &code);
void printHint(std::ostream &out, const std::string &hint);

// Prints "Error: " and the message, with no blank line after it.
void printError(std::ostream &out, const std::string &message);

// What happened when the fixed program was compiled and run again.
enum class VerifyResult {
    Fixed,          // it ran without crashing
    StillCrashes,   // it compiled, but crashed again
    DoesNotCompile, // the compiler found mistakes in it
    TimedOut,       // it ran for too long and was stopped
};

// Prints the result of checking the fixed program, in the same layout as the sections above.
void printVerify(std::ostream &out, VerifyResult result);

// Prints the lines that changed between the two programs: "- " before a removed line, "+ " before
// an added line, and up to 2 unchanged lines around each change. "..." means lines were left out.
void printDiff(std::ostream &out, const std::string &original, const std::string &corrected);
