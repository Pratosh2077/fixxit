#include <iomanip>
#include <iostream>
#include <string>
using namespace std;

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
        cout << left << setw(10) << name << " " << marks[i] << endl;
    }
    cout << "Best: " << top << ", lowest: " << bottom << endl;
}

static void read_option(const string &line, const char *key, int &value)
{
    string tag = string(key) + "=";

    if (line.compare(0, tag.size(), tag) == 0) {
        value = stoi(line.substr(tag.size()));
    }
}

static void show_total(const string &option)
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
    cout << "Round " << rounds << " total: " << total << endl;
}

int main()
{
    cout << "Report card" << endl;
    show_marks();
    show_total("round=2");
    return 0;
}
