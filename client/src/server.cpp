#include "server.hpp"

#include <cpr/cpr.h>
#include <nlohmann/json.hpp>

using nlohmann::json;

static ServerResult failure(const std::string &message) {
    ServerResult result;
    result.error = message;
    return result;
}

// Removes invisible control characters, because some of them can change the user's terminal.
// New lines and tabs stay.
static std::string cleanText(const std::string &text) {
    std::string clean;
    for (char c : text) {
        unsigned char code = static_cast<unsigned char>(c);
        if (c == '\n' || c == '\t' || (code >= 32 && code != 127)) {
            clean += c;
        }
    }
    return clean;
}

// Returns the text in this field, or "" if it is missing or not text.
static std::string textField(const json &object, const std::string &name) {
    if (!object.is_object() || !object.contains(name) || !object[name].is_string()) {
        return "";
    }
    return cleanText(object[name].get<std::string>());
}

// "40" becomes "in 40 seconds", "3000" becomes "in 50 minutes". Anything strange becomes "later".
static std::string whenToRetry(const std::string &retry_after) {
    if (retry_after.empty() || retry_after.size() > 6 ||
        retry_after.find_first_not_of("0123456789") != std::string::npos) {
        return "later";
    }
    int seconds = std::stoi(retry_after);
    if (seconds < 120) {
        return "in " + std::to_string(seconds) + (seconds == 1 ? " second" : " seconds");
    }
    int minutes = (seconds + 59) / 60; // rounded up, so the user never comes back too early
    if (minutes < 120) {
        return "in " + std::to_string(minutes) + " minutes";
    }
    return "in " + std::to_string((minutes + 59) / 60) + " hours";
}

ServerResult readReply(long status, const std::string &retry_after, const std::string &body,
                       bool hint) {
    // "false" means: do not throw an exception when the text is not JSON.
    json reply = json::parse(body, nullptr, false);

    switch (status) {
    case 200:
        break;
    case 400: {
        std::string reason = textField(reply, "error");
        return failure("the server did not accept the request." +
                       (reason.empty() ? "" : "\nIt said: " + reason));
    }
    case 413:
        return failure("the program or its crash report is too big for the server.");
    case 429:
        return failure("too many requests. Try again " + whenToRetry(retry_after) + ".");
    case 503:
        return failure("the AI is busy right now. Try again in a few minutes.");
    default:
        return failure("something went wrong on the server (status " + std::to_string(status) +
                       "). Try again later.");
    }

    ServerResult result;
    result.answer.explanation = textField(reply, "explanation");
    result.answer.fix = textField(reply, "fix");
    result.answer.corrected_code = textField(reply, "corrected_code");
    // A hint has no corrected code.
    bool complete = !result.answer.fix.empty() &&
                    (hint || (!result.answer.explanation.empty() &&
                              !result.answer.corrected_code.empty()));
    if (!complete) {
        return failure("the server sent an answer that Fixit does not understand. Try again.");
    }
    return result;
}

ServerResult askServer(const std::string &server_url, const std::string &body, bool hint,
                       int timeout_seconds) {
    std::string base = server_url;
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }

    // Redirects are off, so the user's code only goes to the server they agreed to.
    cpr::Response reply = cpr::Post(
        cpr::Url{base + "/v1/fix"}, cpr::Body{body},
        cpr::Header{{"Content-Type", "application/json"}}, cpr::Redirect{false},
        cpr::ConnectTimeout{std::chrono::seconds{10}},
        cpr::Timeout{std::chrono::seconds{timeout_seconds}});

    switch (reply.error.code) {
    case cpr::ErrorCode::OK:
        return readReply(reply.status_code, reply.header["Retry-After"], reply.text, hint);
    case cpr::ErrorCode::OPERATION_TIMEDOUT:
        return failure("the server took too long to answer. Try again later.");
    case cpr::ErrorCode::COULDNT_RESOLVE_HOST:
    case cpr::ErrorCode::COULDNT_CONNECT:
        return failure("could not reach " + base + "\nCheck your internet connection.");
    default:
        return failure("could not talk to " + base + "\n" + reply.error.message);
    }
}
