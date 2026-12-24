#pragma once

#include <string>

// Everything the server needs to explain and fix a crash.
struct RequestInput {
    std::string source_file;     // the path the user typed, e.g. "code/buggy.c"
    std::string source;          // the text of that file
    std::string crash_report;    // the collector's report, as JSON text
    std::string compiler_output; // the compiler's warnings, "" if there were none
    bool hint = false;           // true: ask for a hint, false: ask for a full fix
    std::string client_version;  // e.g. "0.1.0"

    // Only for a retry, when the AI's fix did not work. source is still the user's own code.
    // compiler_output is then about previous_code. crash_report is the crash of previous_code
    // when problem is "crash", and the first crash otherwise.
    std::string problem;       // "crash", "compile" or "timeout". Empty: this is not a retry
    std::string previous_code; // the fix that did not work
    int attempt = 0;           // 1 for the first retry, 2 for the second
    std::string previous_file; // where it was saved, to hide the folder in compiler_output
};

// Either body or error is set, never both.
struct RequestResult {
    std::string body;  // the JSON text to send to POST /v1/fix
    std::string error; // why no request could be made
};

// Makes the body for POST /v1/fix (see docs/API.md). It does not send anything.
RequestResult buildRequest(const RequestInput &input);
