#include <iostream>
#include <vector>

int total_steps(const std::vector<int> &steps) {
    int total = 0;
    for (std::size_t i = 0; i <= steps.size(); i++) {
        total += steps.at(i);
    }
    return total;
}

int main() {
    std::cout << "Reading step counts..." << std::endl;
    std::vector<int> steps = {4200, 6100, 5300, 7800, 3900};
    int total = total_steps(steps);
    std::cout << "Total steps: " << total << std::endl;
    std::cout << "Daily average: " << total / static_cast<int>(steps.size()) << std::endl;
    return 0;
}
