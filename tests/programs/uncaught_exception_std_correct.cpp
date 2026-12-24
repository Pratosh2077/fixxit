#include <iostream>
#include <string>
#include <vector>

int read_setting(const std::string &text) {
    try {
        return std::stoi(text);
    } catch (...) {
        return 0;
    }
}

int main() {
    std::cout << "Loading settings..." << std::endl;
    std::vector<std::string> names = {"timeout", "retries", "interval"};
    std::vector<std::string> values = {"30", "N/A", "45"};
    for (std::size_t i = 0; i < values.size(); i++) {
        int value = read_setting(values[i]);
        std::cout << names[i] << " = " << value << std::endl;
    }
    return 0;
}
