#include <stdio.h>
#include <stdlib.h>

#define SIZE 8

int main(void) {
    printf("Preparing data...\n");
    char *buffer = malloc(SIZE);
    for (int i = 0; i < SIZE; i++) {
        buffer[i] = 'A';
    }
    char *more = malloc(100);
    printf("buffer[0] = %c\n", buffer[0]);
    free(more);
    free(buffer);
    return 0;
}
