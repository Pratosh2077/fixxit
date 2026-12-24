// Tests the privacy question that comes before the first request.
#include "consent.hpp"

#include <cstdlib>
#include <iostream>
#include <random>
#include <sstream>

namespace fs = std::filesystem;

static int failures = 0;

static void check(bool ok, const std::string &name) {
    if (!ok) {
        std::cout << "FAILED: " << name << "\n";
        failures++;
    }
}

int main() {
    fs::path folder =
        fs::temp_directory_path() / ("fixit-consent-" + std::to_string(std::random_device{}()));
    fs::path file = folder / "new" / "accepted";

    for (const std::string typed : {"", "\n", "n\n", "no\n", "maybe\n", "yy\n"}) {
        std::istringstream in(typed);
        std::ostringstream out;
        check(!mayWeSend(in, out, "https://x.test", file), "this is not a yes: " + typed);
        check(!fs::exists(file), "a no is not remembered as a yes");
    }

    for (const std::string typed : {"y\n", "Y\n", "yes\n", "y\r\n", "y"}) {
        std::istringstream in(typed);
        std::ostringstream out;
        check(mayWeSend(in, out, "https://x.test", file), "this is a yes: " + typed);
        check(fs::exists(file), "a yes is remembered");
        for (const std::string word : {"https://x.test", "source file", "variables", "to Groq",
                                       "your system", "aged 18 or older",
                                       "runs the AI's fixed program", "at most 2 times"}) {
            check(out.str().find(word) != std::string::npos, "the notice mentions " + word);
        }
        std::istringstream nothing;
        std::ostringstream quiet;
        check(mayWeSend(nothing, quiet, "https://x.test", file) && quiet.str().empty(),
              "the second time there is no question");
        fs::remove(file);
    }

    std::istringstream in("y\n");
    std::ostringstream out;
    check(mayWeSend(in, out, "https://x.test", ""), "a yes works when it cannot be remembered");

    setenv("HOME", "/home/asha", 1);
    unsetenv("XDG_CONFIG_HOME");
    check(consentFile() == "/home/asha/.config/fixit/privacy-accepted-2", "file in the home folder");
    setenv("XDG_CONFIG_HOME", "/settings", 1);
    check(consentFile() == "/settings/fixit/privacy-accepted-2", "file in the settings folder");
    unsetenv("XDG_CONFIG_HOME");
    unsetenv("HOME");
    check(consentFile().empty(), "no home folder means no file");

    fs::remove_all(folder);
    if (failures == 0) {
        std::cout << "All consent tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
