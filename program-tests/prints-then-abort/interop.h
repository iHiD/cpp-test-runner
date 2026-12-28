#pragma once

#include <initializer_list>
#include <string>

namespace interop {

// The line of the code that called a function.
// An int doesn't convert to it, so move(3) doesn't compile.
class Caller {
public:
    static Caller here(int line = __builtin_LINE()) { return Caller(line); }
    int line() const { return line_; }

private:
    explicit Caller(int line) : line_(line) {}
    int line_;
};

// Sends a call and returns the reply's value.
std::string exec(const char* name, Caller at, std::initializer_list<std::string> args = {});

}  // namespace interop
