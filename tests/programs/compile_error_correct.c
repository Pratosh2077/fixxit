#include <stdio.h>

int main(void)
{
    int numbers[4] = {85, 90, 78, 93};
    int total = 0;

    for (int i = 0; i < 4; i++) {
        total += numbers[i];
    }

    printf("Adding numbers\n");
    fflush(stdout);

    printf("Total: %d\n", total);
    return 0;
}
