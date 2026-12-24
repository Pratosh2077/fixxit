#include <iomanip>
#include <iostream>
#include <string>

static const char *names[] = {"Math", "Physics", "Chemistry"};
static const int marks[] = {78, 85, 91};
static const int extra[] = {2, 3, 1, 4};

static void show_marks()
{
    const char *top = names[0];
    const char *bottom = names[0];
    const char *name;
    int best = marks[0];
    int worst = marks[0];

    for (int i = 0; i < 3; i++) {
        name = names[i];
        if (marks[i] > best) {
            best = marks[i];
            top = name;
        }
        if (marks[i] < worst) {
            worst = marks[i];
            bottom = name;
        }
        std::cout << std::left << std::setw(10) << name << " " << marks[i] << std::endl;
    }
    std::cout << "Best: " << top << ", lowest: " << bottom << std::endl;
}

static void read_option(const std::string &line, const char *key, int &value)
{
    std::string tag = std::string(key) + "=";

    if (line.compare(0, tag.size(), tag) == 0) {
        value = std::stoi(line.substr(tag.size()));
    }
}

static void show_total(const std::string &option)
{
    int rounds = 1;
    int count = 0;
    int total = 0;

    read_option(option, "round", rounds);
    read_option(option, "extra", count);
    for (int i = 0; i < 3; i++) {
        total += marks[i];
    }
    for (int i = 0; i < count; i++) {
        total += extra[i];
    }
    std::cout << "Round " << rounds << " total: " << total << std::endl;
}

int main()
{
    std::cout << "Report card" << std::endl;
    show_marks();
    show_total("round=2");
    return 0;
}
