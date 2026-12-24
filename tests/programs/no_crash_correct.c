#include <stdio.h>

int main(void) {
    int scores[] = {85, 90, 78, 93};
    int count = 4;
    int total = 0;
    puts("Checking scores");
    for (int i = 0; i < count; i++) total += scores[i];
    printf("Average: %.1f\n", (double)total / count);
    return 0;
}
