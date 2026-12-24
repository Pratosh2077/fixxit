// Usage: test_compile <folder with the test programs>
#include "compile.hpp"

#include <algorithm>
#include <fstream>
#include <future>
#include <iostream>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

static int failures = 0;

static void check(bool ok, const std::string &name) {
    if (!ok) {
        std::cout << "FAILED: " << name << "\n";
        failures++;
    }
}

static CompileResult build(const fs::path &source, const fs::path &out_dir) {
    return compileProgram(source.string(), out_dir, defaultCompiler(source.string()));
}

static void testSmallPrograms() {
    fs::path folder;
    {
        TempDir temp;
        folder = temp.path();

        fs::path clean = folder / "name with spaces.c";
        std::ofstream(clean) << "int main(void) { return 0; }\n";
        CompileResult ok = build(clean, folder);
        check(ok.status == CompileStatus::Ok, "a correct program compiles");
        check(ok.output.empty(), "a clean program has no warnings");
        check(fs::exists(ok.executable), "the program file is created");
        check(fs::exists(clean), "the source file is still there");

        fs::path unused = folder / "unused.c";
        std::ofstream(unused) << "int main(void) { int x = 1; return 0; }\n";
        CompileResult warned = build(unused, folder);
        check(warned.status == CompileStatus::Ok, "a program with a warning compiles");
        check(warned.output.find("warning") != std::string::npos, "the warning is saved");

        CompileResult missing = compileProgram(clean.string(), folder, "no-such-compiler");
        check(missing.status == CompileStatus::NoCompiler, "a missing compiler is noticed");
    }
    check(!fs::exists(folder), "the temporary folder is deleted");
}

// Builds one test program. Returns an empty text if the result was right.
static std::string tryProgram(const fs::path &source) {
    TempDir temp;
    CompileResult result = build(source, temp.path());
    std::string name = source.filename().string();
    bool should_fail = name.rfind("compile_error", 0) == 0;

    if (should_fail) {
        bool right = result.status == CompileStatus::CompileError &&
                     result.output.find("error") != std::string::npos;
        return right ? "" : name + " should give a compile error";
    }
    return result.status == CompileStatus::Ok ? "" : name + " should compile\n" + result.output;
}

static void testBuggyPrograms(const fs::path &folder) {
    std::vector<fs::path> sources;
    for (const auto &entry : fs::directory_iterator(folder)) {
        if (entry.path().stem().string().find("_buggy") != std::string::npos) {
            sources.push_back(entry.path());
        }
    }
    check(!sources.empty(), "the test programs are found");

    // Build a few at the same time so the test is quick.
    size_t at_once = std::max(1u, std::thread::hardware_concurrency());
    for (size_t start = 0; start < sources.size(); start += at_once) {
        std::vector<std::future<std::string>> running;
        for (size_t i = start; i < std::min(start + at_once, sources.size()); i++) {
            running.push_back(std::async(std::launch::async, tryProgram, sources[i]));
        }
        for (auto &job : running) {
            std::string problem = job.get();
            check(problem.empty(), problem);
        }
    }
    std::cout << "Tried " << sources.size() << " buggy programs\n";
}

int main(int argc, char *argv[]) {
    if (argc != 2) {
        std::cout << "Usage: test_compile <folder with the test programs>\n";
        return 2;
    }
    testSmallPrograms();
    testBuggyPrograms(argv[1]);
    if (failures == 0) {
        std::cout << "All compile tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
