#include <iostream>
#include <vector>

using namespace std;

int main() {
    vector<int> scores = {85, 90, 78, 93};
    int count = scores.size();
    int total = 0;
    cout << "Checking scores" << endl;
    for (int i = 0; i < count; i++) total += scores[i];
    cout << "Average: " << static_cast<double>(total) / count << "\n";
    return 0;
}
