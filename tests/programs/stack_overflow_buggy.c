#include <stdio.h>

int sum_every_other(int n) {
    if (n == 0) {
        return 0;
    }
    return n + sum_every_other(n - 2);
}

int main(void) {
    printf("Calculating total...\n");
    int start = 9;
    int total = sum_every_other(start);
    printf("Total: %d\n", total);
    return 0;
}
