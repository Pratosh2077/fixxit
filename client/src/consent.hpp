#pragma once

#include <filesystem>
#include <istream>
#include <ostream>
#include <string>

// The file that remembers that the user said yes. Empty if there is no place for it.
std::filesystem::path consentFile();

// Tells the user what will be sent and asks if that is okay. Returns true if Fixit may send.
// After a yes, remember_file is created, and the next time there is no question.
bool mayWeSend(std::istream &in, std::ostream &out, const std::string &server_url,
               const std::filesystem::path &remember_file);
