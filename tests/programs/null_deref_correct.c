#include <stdio.h>

int main(void) {
    int value = 0;
    int *p = &value;
    printf("Setting value...\n");
    fflush(stdout);
    *p = 42;
    printf("value = %d\n", value);
    fflush(stdout);
    return 0;
}
