#include "consent.hpp"

#include <cstdlib>
#include <fstream>

namespace fs = std::filesystem;

// Returns the folder in this environment variable, or an empty path if it is not set.
static fs::path folderFrom(const char *name) {
    const char *value = std::getenv(name);
    return value ? fs::path(value) : fs::path();
}

fs::path consentFile() {
    fs::path settings = folderFrom("XDG_CONFIG_HOME");
    if (settings.empty() && !folderFrom("HOME").empty()) {
        settings = folderFrom("HOME") / ".config";
    }
    // Change the number when the notice changes in an important way. Then everyone is asked
    // again, because an old yes was for the old notice. (The first file had no number.)
    return settings.empty() ? fs::path() : settings / "fixit" / "privacy-accepted-2";
}

bool mayWeSend(std::istream &in, std::ostream &out, const std::string &server_url,
               const fs::path &remember_file) {
    std::error_code ignored; // if the file cannot be read or made, we just ask again next time
    if (!remember_file.empty() && fs::exists(remember_file, ignored)) {
        return true;
    }

    out << "To explain this crash, Fixit sends the following to " << server_url << "\n"
        << "and from there to Groq, a company that runs AI models:\n"
           "  - your whole source file\n"
           "  - the values of your variables when it crashed\n"
           "  - the source lines around the crash, and the compiler's warnings\n"
           "  - details about the crash and your system, such as function names and Linux or macOS\n"
           "Fixit's server does not store your code. Groq has its own rules, so do not send\n"
           "passwords or secret code: https://console.groq.com/docs/your-data\n"
           "Fixit then runs the AI's fixed program on this computer to check it.\n"
           "If it does not work, Fixit sends it back with the new problem, at most 2 times.\n"
           "\n"
           "Fixit is for people aged 18 or older.\n"
           "Send it? You will not be asked again after a yes. [y/N] "
        << std::flush;

    std::string answer;
    std::getline(in, answer);
    if (!answer.empty() && answer.back() == '\r') {
        answer.pop_back(); // Windows line ending
    }
    out << "\n";
    if (answer != "y" && answer != "Y" && answer != "yes" && answer != "Yes" && answer != "YES") {
        return false;
    }

    if (!remember_file.empty()) {
        fs::create_directories(remember_file.parent_path(), ignored);
        std::ofstream(remember_file) << "The user agreed to send code to the Fixit server.\n";
    }
    return true;
}
