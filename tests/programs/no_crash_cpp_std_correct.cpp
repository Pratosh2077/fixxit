#include <iostream>
#include <vector>

int main() {
    std::vector<int> scores = {85, 90, 78, 93};
    int count = scores.size();
    int total = 0;
    std::cout << "Checking scores" << std::endl;
    for (int i = 0; i < count; i++) total += scores[i];
    std::cout << "Average: " << static_cast<double>(total) / count << "\n";
    return 0;
}
