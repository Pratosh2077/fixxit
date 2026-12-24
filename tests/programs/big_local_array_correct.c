#include <stdio.h>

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

int main(void)
{
    printf("Starting report\n");
    fflush(stdout);
    int count = 1000;
    int result = average_of_squares(count);
    printf("Average: %d\n", result);
    fflush(stdout);
    return 0;
}
