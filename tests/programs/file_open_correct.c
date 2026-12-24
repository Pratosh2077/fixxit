#include <stdio.h>

int main(void)
{
    int value;
    int total = 0;

    printf("Loading scores\n");
    fflush(stdout);
    FILE *fp = fopen("quarterly_scores.dat", "r");
    if (fp == NULL) return 1;
    while (fscanf(fp, "%d", &value) == 1) {
        total += value;
    }
    fclose(fp);
    printf("Total: %d\n", total);
    fflush(stdout);
    return 0;
}
