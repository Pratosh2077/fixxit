#include <stdio.h>

int main(void) {
    unsigned int total = 0;
    puts("Adding numbers");
    fflush(stdout);
    for (unsigned int i = 1; i != 10; i += 2) total += i;
    printf("Total: %u\n", total);
    return 0;
}
