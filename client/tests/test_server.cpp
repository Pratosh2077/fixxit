// Tests how the client understands the server's replies. It does not use the internet.
#include "server.hpp"

#include <iostream>

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

static int failures = 0;

static void check(bool ok, const std::string &name) {
    if (!ok) {
        std::cout << "FAILED: " << name << "\n";
        failures++;
    }
}

static bool contains(const std::string &text, const std::string &part) {
    return text.find(part) != std::string::npos;
}

static const std::string GOOD =
    R"JSON({"explanation": "E", "fix": "F", "corrected_code": "int x;\n\tint y;", "provider": "p"})JSON";

static void testAnswers() {
    ServerResult result = readReply(200, "", GOOD, false);
    check(result.error.empty(), "a good answer has no error");
    check(result.answer.explanation == "E" && result.answer.fix == "F", "explanation and fix");
    check(result.answer.corrected_code == "int x;\n\tint y;", "code keeps new lines and tabs");

    std::string hint = R"JSON({"explanation": "", "fix": "look at p", "corrected_code": ""})JSON";
    check(readReply(200, "", hint, true).answer.fix == "look at p", "a hint needs no code");
    check(!readReply(200, "", hint, false).error.empty(), "a full fix needs code");

    std::string escape = R"JSON({"explanation": "a\u001b[2Jb\u0007\u007f", "fix": "é", "corrected_code": "c"})JSON";
    ServerResult cleaned = readReply(200, "", escape, false);
    check(cleaned.answer.explanation == "a[2Jb", "control characters are removed");
    check(cleaned.answer.fix == "é", "other languages are kept");

    for (const std::string broken :
         {"", "<html>", "null", "[]", "{}", R"({"explanation": 1, "fix": "F", "corrected_code": "c"})",
          R"({"explanation": "E", "fix": null, "corrected_code": "c"})"}) {
        check(contains(readReply(200, "", broken, false).error, "does not understand"),
              "broken answer: " + broken);
    }
}

static void testErrors() {
    check(contains(readReply(400, "", R"({"error": "bad field"})", false).error, "bad field"),
          "400 shows the server's reason");
    check(!readReply(400, "", "<html>", false).error.empty(), "400 without a reason");
    check(contains(readReply(413, "", "", false).error, "too big"), "413");
    check(contains(readReply(503, "", "", false).error, "busy"), "503");
    for (long status : {500L, 302L, 404L}) {
        check(contains(readReply(status, "", GOOD, false).error, std::to_string(status)),
              "other statuses are errors that show the number");
    }

    const std::string waits[][2] = {
        {"1", "in 1 second."},      {"40", "in 40 seconds."},  {"121", "in 3 minutes."},
        {"3600", "in 60 minutes."}, {"86400", "in 24 hours."}, {"", "again later."},
        {"soon", "again later."},   {"-5", "again later."},    {"99999999999", "again later."}};
    for (const auto &wait : waits) {
        check(contains(readReply(429, wait[0], "", false).error, wait[1]), "429 after " + wait[0]);
    }
}

// Opens a port that accepts connections but never answers, then closes it.
static void testNoAnswer() {
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof(address);
    bool ready = bind(listener, reinterpret_cast<sockaddr *>(&address), size) == 0 &&
                 listen(listener, 1) == 0 &&
                 getsockname(listener, reinterpret_cast<sockaddr *>(&address), &size) == 0;
    check(ready, "the test port opens");
    std::string url = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port));

    check(contains(askServer(url, "{}", false, 1).error, "too long"), "a silent server");
    close(listener);
    check(contains(askServer(url, "{}", false, 5).error, "could not reach " + url), "no server");
}

int main() {
    testAnswers();
    testErrors();
    testNoAnswer();
    if (failures == 0) {
        std::cout << "All server tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
