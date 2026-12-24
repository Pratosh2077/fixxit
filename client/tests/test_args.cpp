#include "args.hpp"

#include <iostream>

static int failures = 0;

static void check(bool ok, const std::string &name) {
    if (!ok) {
        std::cout << "FAILED: " << name << "\n";
        failures++;
    }
}

static bool hasError(const std::vector<std::string> &args) {
    return !parseArgs(args).error.empty();
}

int main() {
    ParseResult simple = parseArgs({"buggy.c"});
    check(simple.error.empty(), "one file is accepted");
    check(simple.options.source_file == "buggy.c", "file name is stored");
    check(simple.options.timeout_seconds == 10, "default timeout is 10");

    ParseResult all = parseArgs({"--hint", "--no-color", "--yes", "--timeout", "3", "--input",
                                 "in.txt", "--server", "http://localhost:8787", "a.cpp"});
    check(all.error.empty(), "all options together are accepted");
    check(all.options.hint && all.options.no_color && all.options.yes, "on/off options are set");
    check(all.options.timeout_seconds == 3, "timeout is stored");
    check(all.options.input_file == "in.txt", "input file is stored");
    check(all.options.server_url == "http://localhost:8787", "server is stored");
    check(all.options.source_file == "a.cpp", "file can come last");

    check(parseArgs({"a.c", "--timeout", "3600"}).error.empty(), "largest timeout is accepted");
    check(parseArgs({"--version"}).options.show_version, "--version works without a file");
    check(!hasError({"--help"}), "--help works without a file");

    check(hasError({}), "no file is an error");
    check(hasError({"a.c", "b.c"}), "two files is an error");
    check(hasError({"notes.txt"}), "wrong file type is an error");
    check(hasError({"a.c", "--banana"}), "unknown option is an error");
    check(hasError({"a.c", "--timeout"}), "missing timeout value is an error");
    check(hasError({"a.c", "--input", "--hint"}), "option in place of a value is an error");
    check(hasError({"a.c", "--timeout", "0"}), "zero timeout is an error");
    check(hasError({"a.c", "--timeout", "-5"}), "negative timeout is an error");
    check(hasError({"a.c", "--timeout", "3601"}), "too large timeout is an error");
    check(hasError({"a.c", "--timeout", "5abc"}), "timeout with letters is an error");
    check(hasError({"a.c", "--server", "localhost:8787"}), "server without http:// is an error");
    check(!hasError({"a.c", "--server", "https://x.test"}), "https:// server is accepted");

    check(isSupportedSource("x.cc") && isSupportedSource("x.cxx"), "other C++ endings work");

    if (failures == 0) {
        std::cout << "All argument tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
