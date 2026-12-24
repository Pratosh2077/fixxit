#include <iostream>

using namespace std;

int main() {
    unsigned int total = 0;
    cout << "Adding numbers" << endl;
    for (unsigned int i = 1; i != 10; i += 2) total += i;
    cout << "Total: " << total << "\n";
    return 0;
}
