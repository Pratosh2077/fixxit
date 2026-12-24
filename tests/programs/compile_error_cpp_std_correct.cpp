#include <iostream>

int main()
{
    int numbers[4] = {85, 90, 78, 93};
    int total = 0;

    for (int i = 0; i < 4; i++) {
        total += numbers[i];
    }

    std::cout << "Adding numbers" << std::endl;

    std::cout << "Total: " << total << std::endl;
    return 0;
}
