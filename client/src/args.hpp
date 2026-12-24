#pragma once

#include <string>
#include <vector>

// Everything the user can ask for on the command line.
struct Options {
    std::string source_file;   // the program to fix, e.g. buggy.c
    std::string input_file;    // --input FILE: given to the program as stdin
    std::string server_url;    // --server URL, empty means the normal server
    int timeout_seconds = 10;  // --timeout SECONDS
    bool hint = false;         // --hint
    bool no_color = false;     // --no-color
    bool yes = false;          // --yes: send without asking first
    bool show_version = false; // --version
    bool show_help = false;    // --help
};

// error is empty when the arguments were fine.
struct ParseResult {
    Options options;
    std::string error;
};

// args must not include the program name (argv[0]).
ParseResult parseArgs(const std::vector<std::string> &args);

// True for .c, .cpp, .cc and .cxx files.
bool isSupportedSource(const std::string &path);

std::string helpText();
