#include <iostream>

using namespace std;

int main()
{
    int numbers[4] = {85, 90, 78, 93};
    int total = 0;

    for (int i = 0; i < 4; i++) {
        total += numbers[i];
    }

    cout << "Adding numbers" << endl;

    cout << "Total: " << total << endl;
    return 0;
}
