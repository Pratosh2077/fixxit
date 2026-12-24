#include <stdio.h>

#define SIZE 10

int numbers[SIZE];

int main(void) {
    volatile int index = 25000000;
    printf("Storing number...\n");
    if (index < 0 || index >= SIZE) {
        printf("Invalid input\n");
        return 0;
    }
    numbers[index] = 42;
    printf("numbers[%d] = %d\n", index, numbers[index]);
    return 0;
}
