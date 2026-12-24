// Tests saving the fixed code and checking that it works.
#include "compile.hpp"
#include "verify.hpp"

#include <fstream>
#include <iostream>
#include <sstream>

namespace fs = std::filesystem;

static int failures = 0;

static void check(bool ok, const std::string &name) {
    if (!ok) {
        std::cout << "FAILED: " << name << "\n";
        failures++;
    }
}

static std::string readFile(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

static void testSave() {
    TempDir temp;
    fs::path source = temp.path() / "my prog.v2.cpp";
    std::ofstream(source) << "original";

    fs::path first = saveFixedCode(source.string(), "one\n");
    check(first == temp.path() / "my prog.v2_fixed.cpp", "the name gets _fixed: " + first.string());
    fs::path second = saveFixedCode(source.string(), "two\n");
    check(second == temp.path() / "my prog.v2_fixed2.cpp", "a taken name gets a number");
    check(readFile(first) == "one\n" && readFile(second) == "two\n", "both fixes are kept");
    check(readFile(source) == "original", "the original is not changed");

    check(writeCode(first, "x") && readFile(first) == "x", "a retry replaces the text");

    fs::path missing = temp.path() / "no such folder" / "a.c";
    check(saveFixedCode(missing.string(), "x").empty(), "a folder we cannot write to");
}

// The time limit includes the start of the debugger, which can take seconds on a fresh Mac.
static FixCheck tryCode(const std::string &code, int timeout_seconds = 10) {
    TempDir temp;
    std::ofstream(temp.path() / "helper.h") << "#define NUMBER 3\n";
    fs::path fixed = temp.path() / "a_fixed.c";
    std::ofstream(fixed) << code;
    fs::path work_dir = temp.path() / "work";
    fs::create_directory(work_dir);
    return checkFix(fixed, work_dir, "", timeout_seconds);
}

int main() {
    testSave();

    FixCheck broken = tryCode("int main(void) { return x; }\n");
    check(broken.error.empty() && broken.result == VerifyResult::DoesNotCompile &&
              !broken.compiler_output.empty(),
          "code that does not compile");

    FixCheck good = tryCode("#include \"helper.h\"\nint main(void) { return NUMBER; }\n");
    check(good.error.empty() && good.result == VerifyResult::Fixed && good.run.exit_code == 3,
          "no crash means fixed, whatever the exit code is. Files next to it can be included");
    FixCheck crash = tryCode("int main(void) { int *volatile p = 0; return *p; }\n");
    check(crash.error.empty() && crash.result == VerifyResult::StillCrashes &&
              crash.run.crash.signal == "SIGSEGV",
          "it still crashes");
    FixCheck slow = tryCode("int main(void) { for (;;); }\n", 2);
    check(slow.error.empty() && slow.result == VerifyResult::TimedOut, "it never ends");

    if (failures == 0) {
        std::cout << "All verify tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
