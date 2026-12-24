#include <stdio.h>
#include <string.h>

static char slots[3][16];

char *find_slot(int id)
{
    if (id >= 1 && id <= 3) {
        return slots[id - 1];
    }
    return NULL;
}

void save_name(int id, const char *name)
{
    strcpy(find_slot(id), name);
    printf("Saved %d: %s\n", id, find_slot(id));
    fflush(stdout);
}

int main(void)
{
    printf("Saving names\n");
    fflush(stdout);
    save_name(1, "Asha");
    save_name(2, "Ravi");
    save_name(3, "Meera");
    return 0;
}
