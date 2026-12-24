#include <stdio.h>

struct limits {
    int low;
    int high;
};

struct config {
    const char *name;
    const struct limits *limits;
};

struct sensor {
    const struct config *config;
};

static const struct limits room_limits = {180, 260};

void setup_sensor(struct sensor *s) {
    static struct config cfg = {"Room", &room_limits};
    s->config = &cfg;
}

int median(const int *values, int count) {
    int sorted[8];
    for (int i = 0; i < count; i++) {
        int v = values[i];
        int j = i;
        while (j > 0 && sorted[j - 1] > v) {
            sorted[j] = sorted[j - 1];
            j--;
        }
        sorted[j] = v;
    }
    return sorted[count / 2];
}

int main(void) {
    printf("Checking sensor...\n");
    int readings[8] = {212, 215, 219, 224, 221, 218, 216, 220};
    struct sensor s;
    setup_sensor(&s);
    int mid = median(readings, 8);
    const struct limits *lim = s.config->limits;
    if (mid < lim->low || mid > lim->high) {
        printf("%s: %d (out of range)\n", s.config->name, mid);
    } else {
        printf("%s: %d (ok)\n", s.config->name, mid);
    }
    return 0;
}
