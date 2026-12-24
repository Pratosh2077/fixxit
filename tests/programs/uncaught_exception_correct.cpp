#include <iostream>
#include <string>
#include <vector>
using namespace std;

int read_setting(const string &text) {
    try {
        return stoi(text);
    } catch (...) {
        return 0;
    }
}

int main() {
    cout << "Loading settings..." << endl;
    vector<string> names = {"timeout", "retries", "interval"};
    vector<string> values = {"30", "N/A", "45"};
    for (size_t i = 0; i < values.size(); i++) {
        int value = read_setting(values[i]);
        cout << names[i] << " = " << value << endl;
    }
    return 0;
}
