#include <iostream>
#include <vector>
using namespace std;

int total_steps(const vector<int> &steps) {
    int total = 0;
    for (size_t i = 0; i <= steps.size(); i++) {
        total += steps.at(i);
    }
    return total;
}

int main() {
    cout << "Reading step counts..." << endl;
    vector<int> steps = {4200, 6100, 5300, 7800, 3900};
    int total = total_steps(steps);
    cout << "Total steps: " << total << endl;
    cout << "Daily average: " << total / static_cast<int>(steps.size()) << endl;
    return 0;
}
