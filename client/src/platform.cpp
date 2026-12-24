#include "platform.hpp"

#include <cctype>
#include <cstdlib>

#include <unistd.h>

// Returns the environment variable, or "" if it is not set.
static std::string getEnv(const char *name) {
    const char *value = std::getenv(name);
    return value ? value : "";
}

// True if both normal output and errors go to a terminal, not to a file or another program.
// We check both because color codes in a saved file are unreadable.
static bool isTerminal() {
    return isatty(STDOUT_FILENO) && isatty(STDERR_FILENO);
}

bool initConsole() {
    if (!isTerminal()) {
        return false;
    }
    std::string terminal = getEnv("TERM");
    if (terminal.empty() || terminal == "dumb") {
        return false;
    }
    // Many tools follow this rule: https://no-color.org
    return getEnv("NO_COLOR").empty();
}

bool isUtf8Locale(const std::string &lc_all, const std::string &lc_ctype, const std::string &lang) {
    std::string locale = !lc_all.empty() ? lc_all : !lc_ctype.empty() ? lc_ctype : lang;
    for (char &letter : locale) {
        letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
    }
    return locale.find("utf-8") != std::string::npos || locale.find("utf8") != std::string::npos;
}

bool supportsEmoji() {
    if (!isTerminal()) {
        return false;
    }
    // "linux" is the text-only screen without a desktop. It has no emoji.
    std::string terminal = getEnv("TERM");
    if (terminal.empty() || terminal == "dumb" || terminal == "linux") {
        return false;
    }
    return isUtf8Locale(getEnv("LC_ALL"), getEnv("LC_CTYPE"), getEnv("LANG"));
}
