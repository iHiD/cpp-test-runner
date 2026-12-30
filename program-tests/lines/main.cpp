#include <string>
#include <vector>

#include "maze.h"

int walk(int steps) {
    int done = 0;
    for (int i = 0; i < steps; i++) {
        move();
        done += 1;
    }
    return done;
}

void record(std::vector<std::string>& log, const std::string& entry) { log.push_back(entry); }

int main() {
    int moved = walk(2);
    std::vector<std::string> log;
    record(log, "walked");
    if (can_move()) moved += walk(1);
    for (const auto& entry : log) {
        turn_left();
    }
}
