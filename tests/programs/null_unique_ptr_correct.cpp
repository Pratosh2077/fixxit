#include <iostream>
#include <memory>
#include <string>
#include <vector>
using namespace std;

struct Item {
    string name;
    int price;
};

unique_ptr<Item> lookup_item(const vector<Item> &items, const string &name) {
    for (const Item &entry : items) {
        if (entry.name == name) {
            return make_unique<Item>(entry);
        }
    }
    return nullptr;
}

int main() {
    cout << "Looking up prices..." << endl;
    vector<Item> items = {{"pen", 15}, {"notebook", 60}, {"stapler", 120}};
    vector<string> wanted = {"notebook", "eraser", "pen"};
    for (size_t i = 0; i < wanted.size(); i++) {
        unique_ptr<Item> item = lookup_item(items, wanted[i]);
        if (item) {
            cout << wanted[i] << " = " << (*item).price << endl;
        } else {
            cout << wanted[i] << " is not listed" << endl;
        }
    }
    return 0;
}
