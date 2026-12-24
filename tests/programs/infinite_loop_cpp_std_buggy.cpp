#include <iostream>

int main() {
    unsigned int total = 0;
    std::cout << "Adding numbers" << std::endl;
    for (unsigned int i = 1; i != 10; i += 2) total += i;
    std::cout << "Total: " << total << "\n";
    return 0;
}
