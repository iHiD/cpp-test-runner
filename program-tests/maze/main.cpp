#include <iostream>

#include "maze.h"

int main() {
    move();
    turn_left();
    if (can_move()) {
        move();
    }
    std::cout << "Finished\n";
}
