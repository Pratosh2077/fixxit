#include <stdio.h>

int main(void)
{
    int quantity = 0;

    printf("Enter quantity: ");
    fflush(stdout);
    scanf("%d", &quantity);
    printf("Quantity: %d\n", quantity);
    fflush(stdout);
    printf("Total: %d\n", quantity * 25);
    fflush(stdout);
    return 0;
}
