#include <stdio.h>

char first_letter(void) {
    char word[8];
    scanf("%7s", word);
    return word[0];
}

int main(void) {
    puts("Enter a word:");
    char c = first_letter();
    printf("First letter: %c\n", c);
    return 0;
}
