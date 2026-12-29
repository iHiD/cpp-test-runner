#include "maze.h"

void walk(int steps, int speed) {
    int unused = 0;
    for (int i = 0; i < steps; i++) {
        move();
    }
}

int main() {
    walk(1, 2);
}
