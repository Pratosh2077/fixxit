#pragma once

#include <string>

// Returns true if Fixit may print colors. That is false when the output goes to a file or
// another program, on very simple terminals, and when the user has set NO_COLOR.
bool initConsole();

// True if the terminal can probably show emoji.
bool supportsEmoji();

// True if these language settings use UTF-8, the text format that contains emoji.
// The first one that is not empty decides, as in every Linux and macOS program.
bool isUtf8Locale(const std::string &lc_all, const std::string &lc_ctype, const std::string &lang);
