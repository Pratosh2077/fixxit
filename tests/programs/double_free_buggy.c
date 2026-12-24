#include <stdio.h>
#include <stdlib.h>

struct order {
    int id;
    int quantity;
};

void finish_order(struct order *o) {
    printf("order %d: %d items\n", o->id, o->quantity);
    free(o);
}

int main(void) {
    printf("Processing order...\n");
    struct order *o = malloc(sizeof(struct order));
    o->id = 7;
    o->quantity = 3;
    finish_order(o);
    free(o);
    printf("Done.\n");
    return 0;
}
