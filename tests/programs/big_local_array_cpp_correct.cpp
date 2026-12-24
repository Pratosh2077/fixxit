#include <iostream>

using namespace std;

int average_of_squares(int n)
{
    static int values[10000000];
    int sum = 0;

    for (int i = 0; i < n; i++) {
        values[i] = i * i;
        sum += values[i];
    }
    return sum / n;
}

int main()
{
    cout << "Starting report" << endl;
    int count = 1000;
    int result = average_of_squares(count);
    cout << "Average: " << result << endl;
    return 0;
}
