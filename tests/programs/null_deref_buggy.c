#include <stdio.h>

int main(void) {
    int *p = NULL;
    printf("Setting value...\n");
    fflush(stdout);
    *p = 42;
    return 0;
}
