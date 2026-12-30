#include "interop.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>

namespace {

// No destructor, catch block or atexit handler in the student's code runs after _Exit.
[[noreturn]] void stop(int code) {
    std::cout.flush();
    std::fflush(nullptr);
    std::_Exit(code);
}

class Pipes {
public:
    Pipes() {
        const char* calls_path = std::getenv("INTEROP_CALLS");
        const char* replies_path = std::getenv("INTEROP_REPLIES");

        if (calls_path && replies_path) {
            calls_.open(calls_path);
            replies_.open(replies_path);
        }
        if (!calls_.is_open() || !replies_.is_open()) {
            std::cerr << "INTEROP_CALLS and INTEROP_REPLIES must name the two pipes.\n";
            std::_Exit(1);
        }
        send("program_started", 0, {});
    }

    std::string send(const char* name, int line, std::initializer_list<std::string> args) {
        calls_ << name << '\t' << line;
        for (const std::string& arg : args) {
            calls_ << '\t' << arg;
        }
        calls_ << '\n' << std::flush;

        std::string reply;
        if (!std::getline(replies_, reply)) {
            stop(1);
        }
        std::string::size_type tab = reply.find('\t');
        std::string status = reply.substr(0, tab);
        if (status == "done") {
            stop(0);
        }
        if (status != "ok") {
            stop(1);
        }
        return tab == std::string::npos ? "" : reply.substr(tab + 1);
    }

private:
    std::ofstream calls_;
    std::ifstream replies_;
};

Pipes& pipes() {
    static Pipes pipes;
    return pipes;
}

// The program reports that it started before main runs, even if it never makes a call.
Pipes& connected = pipes();

}  // namespace

namespace interop {

std::string exec(const char* name, Caller at, std::initializer_list<std::string> args) {
    return pipes().send(name, at.line(), args);
}

}  // namespace interop
