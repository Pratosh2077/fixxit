#include <iostream>
#include <memory>
#include <string>
#include <vector>

struct Item {
    std::string name;
    int price;
};

std::unique_ptr<Item> lookup_item(const std::vector<Item> &items, const std::string &name) {
    for (const Item &entry : items) {
        if (entry.name == name) {
            return std::make_unique<Item>(entry);
        }
    }
    return nullptr;
}

int main() {
    std::cout << "Looking up prices..." << std::endl;
    std::vector<Item> items = {{"pen", 15}, {"notebook", 60}, {"stapler", 120}};
    std::vector<std::string> wanted = {"notebook", "eraser", "pen"};
    for (std::size_t i = 0; i < wanted.size(); i++) {
        std::unique_ptr<Item> item = lookup_item(items, wanted[i]);
        if (item) {
            std::cout << wanted[i] << " = " << (*item).price << std::endl;
        } else {
            std::cout << wanted[i] << " is not listed" << std::endl;
        }
    }
    return 0;
}
