#include <iostream>
#include <string>
using namespace std;

class Shape {
public:
    Shape(const string &label) : name(label) {
        report();
    }
    virtual ~Shape() {}
    virtual double area() const = 0;
    void report() const {
        cout << name << " area = " << area() << endl;
    }

private:
    string name;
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
    cout << "Measuring shapes..." << endl;
    Circle c(2.0);
    cout << "Done" << endl;
    return 0;
}
