#include "maze.h"

// The traced copy adds a watcher after `int steps;`, and a jump to `case 1` can't cross it, so the traced copy doesn't compile.
int main() {
    switch (1) {
    case 0:
        int steps;
        steps = 1;
        (void)steps;
        break;
    case 1:
        move();
    }
}
