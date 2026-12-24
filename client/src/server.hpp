#pragma once

#include <string>

// Used when the user does not give --server.
inline const std::string DEFAULT_SERVER_URL = "https://fixit-server.fixit-cbc.workers.dev";

// The AI's answer (see docs/API.md).
struct Answer {
    std::string explanation;
    std::string fix;            // in hint mode this is the hint
    std::string corrected_code; // only used in fix mode
};

// error is empty when there is an answer.
struct ServerResult {
    Answer answer;
    std::string error;
};

// Sends the request body to POST /v1/fix on the server and waits for the answer.
ServerResult askServer(const std::string &server_url, const std::string &body, bool hint,
                       int timeout_seconds = 120);

// Turns the server's reply into an answer or an error message.
// status is the HTTP status code. retry_after is the Retry-After header, "" if there was none.
ServerResult readReply(long status, const std::string &retry_after, const std::string &body,
                       bool hint);
