#include <iostream>

char first_letter() {
    char word[8];
    std::cin.width(8);
    std::cin >> word;
    return word[0];
}

int main() {
    std::cout << "Enter a word:\n";
    char c = first_letter();
    std::cout << "First letter: " << c << "\n";
    return 0;
}
