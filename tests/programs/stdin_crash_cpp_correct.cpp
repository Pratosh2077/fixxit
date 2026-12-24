#include <iostream>

using namespace std;

char first_letter() {
    char word[8];
    cin.width(8);
    cin >> word;
    return word[0];
}

int main() {
    cout << "Enter a word:\n";
    char c = first_letter();
    cout << "First letter: " << c << "\n";
    return 0;
}
