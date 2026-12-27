#include <stdexcept>

#include "maze.h"

int divide(int total, int parts)
{
    if (parts == 0)
        throw std::invalid_argument("parts must not be zero");
    return total / parts;
}

int share(int total)
{
    return divide(total, 0);
}

int main()
{
    move();
    return share(10);
}
