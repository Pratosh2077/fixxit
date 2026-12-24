#include <stdio.h>

int main(void) {
    volatile int divisor = 0;
    printf("Computing result...\n");
    if (divisor == 0) {
        printf("Invalid input\n");
        return 0;
    }
    int result = 10 / divisor;
    printf("result = %d\n", result);
    return 0;
}
