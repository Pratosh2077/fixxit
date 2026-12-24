// Tests the JSON that the client will send to the server.
#include "request.hpp"

#include <nlohmann/json.hpp>

#include <iostream>

using nlohmann::json;

static int failures = 0;

static void check(bool ok, const std::string &name) {
    if (!ok) {
        std::cout << "FAILED: " << name << "\n";
        failures++;
    }
}

static RequestInput example() {
    RequestInput input;
    input.source_file = "buggy.c";
    input.source = "int main(void) {\n  int *p = 0;\n  *p = 1; // \"quotes\" and \\n\n}\n";
    input.crash_report = R"JSON({"signal": "SIGSEGV", "raw_signal": null,
        "crash_frame": {"file": "buggy.c", "line": 3, "locals": {"p": "0x0 (NULL)"}},
        "source_context": "> 3:   *p = 1;", "a_new_field": 5})JSON";
    input.client_version = "0.1.0";
    return input;
}

// Builds the request and reads it back, as the server will.
static json send(const RequestInput &input) {
    RequestResult result = buildRequest(input);
    check(result.error.empty(), "no error: " + result.error);
    return json::parse(result.body, nullptr, false);
}

static void testAllFields() {
    RequestInput input = example();
    json request = send(input);
    check(request.size() == 7, "there are exactly 7 fields");
    check(request["language"] == "c", "language");
    check(request["source"] == input.source, "the source is unchanged");
    check(request["crash_report"] == json::parse(input.crash_report),
          "the whole crash report is sent, also fields we do not know");
    check(request["compiler_output"] == "", "no warnings gives an empty text, not null");
    check(request["mode"] == "fix", "mode is fix");
    check(request["client_version"] == "0.1.0", "client version");
#if defined(__APPLE__)
    check(request["platform"] == "macos", "platform");
#else
    check(request["platform"] == "linux", "platform");
#endif

    input.hint = true;
    check(send(input)["mode"] == "hint", "mode is hint");
    for (const std::string name : {"a.cpp", "a.cc", "a.cxx", "my.c/a.cpp"}) {
        input.source_file = name;
        check(send(input)["language"] == "cpp", name + " is C++");
    }
}

static void testCompilerOutput() {
    RequestInput input = example();
    input.source_file = "/home/asha/my code/buggy.c";
    input.compiler_output = "/home/asha/my code/buggy.c:3:3: warning: one\n"
                            "/home/asha/my code/buggy.c:4:1: warning: two\n";
    check(send(input)["compiler_output"] == "buggy.c:3:3: warning: one\nbuggy.c:4:1: warning: two\n",
          "the user's folder is not sent");

    input.compiler_output = "In file included from /home/asha/my code/buggy.c:1:\n"
                            "/home/asha/my code/lists/list.h:2:5: warning: one\n"
                            "/home/asha/my code/../other.h:3:5: warning: two\n"
                            "/usr/include/stdio.h:4:5: note: three\n";
    check(send(input)["compiler_output"] == "In file included from buggy.c:1:\n"
                                            "lists/list.h:2:5: warning: one\n"
                                            "../other.h:3:5: warning: two\n"
                                            "/usr/include/stdio.h:4:5: note: three\n",
          "the user's folder is not sent for header files");
    input.source_file = "a/buggy.c";
    input.compiler_output = "a/buggy.c:1:1: error\ndata/list.h:2:2: error\n";
    check(send(input)["compiler_output"] == "buggy.c:1:1: error\ndata/list.h:2:2: error\n",
          "other folders are not changed");

    input = example();
    input.compiler_output.clear();
    for (int i = 0; i < 2000; i++) {
        input.compiler_output += "warning " + std::to_string(i) + "\n";
    }
    std::string sent = send(input)["compiler_output"];
    check(sent.size() < 10 * 1024 + 20, "long warnings are cut");
    check(sent.find("warning 0\n") == 0, "the first warnings are kept");
    std::string ending = "\n... (cut)";
    check(sent.size() > ending.size() &&
              sent.compare(sent.size() - ending.size(), ending.size(), ending) == 0,
          "it is cut after a whole line");

    input.compiler_output = std::string(20000, 'x');
    check(send(input)["compiler_output"] == std::string(10 * 1024, 'x') + "... (cut)",
          "one very long line is cut too");
}

static void testRetry() {
    RequestInput input = example();
    input.source_file = "/home/asha/buggy.c";
    input.problem = "compile";
    input.previous_code = "int x";
    input.attempt = 1;
    input.previous_file = "/home/asha/buggy_fixed.c";
    input.compiler_output = "/home/asha/buggy_fixed.c:1:6: error: expected ;\n";
    json request = send(input);
    check(request.size() == 10, "a retry has three extra fields");
    check(request["mode"] == "retry" && request["problem"] == "compile" &&
              request["previous_code"] == "int x" && request["attempt"] == 1,
          "the retry fields");
    check(request["source"] == input.source, "source is still the user's own code");
    check(request["compiler_output"] == "buggy_fixed.c:1:6: error: expected ;\n",
          "the user's folder is not sent in a retry");

    input.previous_code = std::string(50 * 1024, 'x');
    check(buildRequest(input).error.empty(), "a fix of exactly 50 KB is allowed");
    input.previous_code += "x";
    check(!buildRequest(input).error.empty(), "a bigger fix is an error");
}

static void testLimitsAndErrors() {
    RequestInput input = example();
    input.source = std::string(50 * 1024, 'x');
    check(buildRequest(input).error.empty(), "exactly 50 KB is allowed");
    input.source += "x";
    RequestResult too_big = buildRequest(input);
    check(!too_big.error.empty() && too_big.body.empty(), "more than 50 KB is an error");

    for (const std::string report : {"", "not json", "[]", "{}",
                                     "{\"signal\": null, \"exit_code\": 0}"}) {
        input = example();
        input.crash_report = report;
        RequestResult result = buildRequest(input);
        check(!result.error.empty() && result.body.empty(), "nothing to send for: " + report);
    }

    input = example();
    input.source = "// caf\xe9\n"; // an old text format, not valid UTF-8
    check(send(input)["source"] == "// caf\xef\xbf\xbd\n", "a strange byte does not stop us");
}

int main() {
    testAllFields();
    testCompilerOutput();
    testRetry();
    testLimitsAndErrors();
    if (failures == 0) {
        std::cout << "All request tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
