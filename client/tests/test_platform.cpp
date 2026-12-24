// Tests the parts of platform.cpp that do not need a real terminal.
#include "platform.hpp"

#include <iostream>

static int failures = 0;

static void check(bool ok, const std::string &name) {
    if (!ok) {
        std::cout << "FAILED: " << name << "\n";
        failures++;
    }
}

int main() {
    check(isUtf8Locale("", "", "en_IN.UTF-8"), "LANG with UTF-8");
    check(isUtf8Locale("", "", "en_US.utf8"), "the other spelling of UTF-8");
    check(isUtf8Locale("", "UTF-8", ""), "macOS sometimes sets only LC_CTYPE");
    check(!isUtf8Locale("", "", ""), "nothing is set");
    check(!isUtf8Locale("", "", "C"), "the plain C locale");
    check(!isUtf8Locale("C", "", "en_US.UTF-8"), "LC_ALL is stronger than LANG");
    check(isUtf8Locale("C.UTF-8", "C", "C"), "LC_ALL is stronger than LC_CTYPE");
    check(!isUtf8Locale("", "C", "en_US.UTF-8"), "LC_CTYPE is stronger than LANG");

    if (failures == 0) {
        std::cout << "All platform tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
