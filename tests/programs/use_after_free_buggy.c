#include <stdio.h>
#include <stdlib.h>

struct student {
    char *name;
    int marks;
};

int main(void) {
    printf("Reading student record...\n");
    struct student *s = malloc(sizeof(struct student));
    s->name = "Asha";
    s->marks = 90;
    free(s);
    char first = s->name[0];
    printf("first letter = %c, marks = %d\n", first, s->marks);
    return 0;
}
