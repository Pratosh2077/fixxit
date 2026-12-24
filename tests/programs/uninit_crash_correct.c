#include <stdio.h>
#include <string.h>

static const char *names[] = {"Math", "Physics", "Chemistry"};
static const int marks[] = {78, 85, 91};
static const int extra[] = {2, 3, 1, 4};

static void show_marks(void)
{
    const char *top = names[0];
    const char *bottom = names[0];
    const char *name;
    int best = marks[0];
    int worst = marks[0];
    int i;

    for (i = 0; i < 3; i++) {
        name = names[i];
        if (marks[i] > best) {
            best = marks[i];
            top = name;
        }
        if (marks[i] < worst) {
            worst = marks[i];
            bottom = name;
        }
        printf("%-10s %d\n", name, marks[i]);
        fflush(stdout);
    }
    printf("Best: %s, lowest: %s\n", top, bottom);
    fflush(stdout);
}

static void read_option(const char *line, const char *key, int *value)
{
    size_t len = strlen(key);

    if (strncmp(line, key, len) == 0 && line[len] == '=') {
        sscanf(line + len + 1, "%d", value);
    }
}

static void show_total(const char *option)
{
    int count = 0;
    int rounds = 1;
    int total = 0;
    int i;

    read_option(option, "round", &rounds);
    read_option(option, "extra", &count);
    for (i = 0; i < 3; i++) {
        total += marks[i];
    }
    for (i = 0; i < count; i++) {
        total += extra[i];
    }
    printf("Round %d total: %d\n", rounds, total);
    fflush(stdout);
}

int main(void)
{
    printf("Report card\n");
    fflush(stdout);
    show_marks();
    show_total("round=2");
    return 0;
}
