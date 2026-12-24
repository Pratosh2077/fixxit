#include <iostream>
#include <string>

class Shape {
public:
    Shape(const std::string &label) : name(label) {
        report();
    }
    virtual ~Shape() {}
    virtual double area() const = 0;
    void report() const {
        std::cout << name << " area = " << area() << std::endl;
    }

private:
    std::string name;
};

class Circle : public Shape {
public:
    Circle(double r) : Shape("circle"), radius(r) {}
    double area() const override {
        return 3.14 * radius * radius;
    }

private:
    double radius;
};

int main() {
    std::cout << "Measuring shapes..." << std::endl;
    Circle c(2.0);
    std::cout << "Done" << std::endl;
    return 0;
}
