#include <stdio.h>
#include <stdlib.h>

#define SIZE 8

int main(void) {
    printf("Preparing data...\n");
    char *buffer = malloc(SIZE);
    for (int i = 0; i < 64; i++) {
        buffer[i] = 'A';
    }
    char *more = malloc(100);
    printf("buffer[0] = %c, more = %p\n", buffer[0], (void *)more);
    return 0;
}
