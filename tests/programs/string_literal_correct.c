#include <ctype.h>
#include <stdio.h>

void capitalize(char *word)
{
    word[0] = toupper(word[0]);
}

int main(void)
{
    printf("Preparing titles\n");
    fflush(stdout);
    char first[] = "report";
    char second[] = "budget";
    char third[] = "summary";
    capitalize(first);
    printf("%s\n", first);
    fflush(stdout);
    capitalize(second);
    printf("%s\n", second);
    fflush(stdout);
    capitalize(third);
    printf("%s\n", third);
    fflush(stdout);
    return 0;
}
