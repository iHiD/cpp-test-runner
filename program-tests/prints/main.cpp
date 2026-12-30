#include <cstdio>
#include <iostream>
#include <string>

#include "maze.h"

std::string greet(const std::string& name) {
    std::cout << "greeting " << name << "\n";
    return "hello " + name;
}

int main() {
    std::cout << "Start: " << greet("maze") << std::endl;
    move(); std::cout << "moved\n";
    printf("%d steps\n", 1);
    puts("done");
    std::cout << "tab\there";
}
