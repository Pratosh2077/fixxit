#include <stdio.h>

int main(void) {
    volatile int divisor = 0;
    printf("Computing result...\n");
    int result = 10 / divisor;
    printf("result = %d\n", result);
    return 0;
}
