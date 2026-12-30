// Sends the line tracer's events to the caller, on the calls pipe named by INTEROP_CALLS.
// bin/build-program.sh links this into the traced copy of the program only.
//
// The interop layer writes world calls to the same pipe through its own stream, and flushes each one.
// This file writes each line's events with one write, so the two never interleave.

#include "worlds_trace.hpp"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>

namespace worlds {

namespace {

constexpr long line_limit = 10000;

Frame* top = nullptr;
int pipe_fd = -1;
// Lines that run before main, while static objects are set up, aren't sent.
bool started = false;
bool stopped = false;
long lines_sent = 0;
std::string events;

bool sending() { return started && !stopped && pipe_fd >= 0; }

// A tab, a new line, a carriage return and a backslash inside a field are written as \t, \n, \r and \\.
void add_field(std::string_view text) {
    events += '\t';
    for (char c : text) {
        switch (c) {
        case '\t': events += "\\t"; break;
        case '\n': events += "\\n"; break;
        case '\r': events += "\\r"; break;
        case '\\': events += "\\\\"; break;
        default: events += c;
        }
    }
}

void send_events() {
    const char* data = events.data();
    size_t left = events.size();
    while (left > 0) {
        ssize_t written = write(pipe_fd, data, left);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) break;
        data += written;
        left -= static_cast<size_t>(written);
    }
    events.clear();
}

void connect() {
    const char* path = std::getenv("INTEROP_CALLS");
    pipe_fd = path ? open(path, O_WRONLY | O_CLOEXEC) : -1;
    started = true;
}

}  // namespace

std::string quote(std::string_view text, char mark) {
    std::string out(1, mark);
    for (char c : text) {
        if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c == '\\') out += "\\\\";
        else if (c == mark) { out += '\\'; out += c; }
        else out += c;
    }
    return out + mark;
}

std::string number(double value) {
    if (std::isnan(value)) return "nan";
    if (std::isinf(value)) return value < 0 ? "-inf" : "inf";
    char digits[32];
    auto result = std::to_chars(digits, digits + sizeof digits, value);
    return std::string(digits, result.ptr);
}

Var::Var(const char* name) : name(name), frame(top) {
    if (frame) {
        older = frame->newest;
        (older ? older->newer : frame->oldest) = this;
        frame->newest = this;
    }
}

void Var::leave() {
    if (frame) {
        frame->send_changes();
        frame->newest = older;
        (older ? older->newer : frame->oldest) = nullptr;
        if (sending() && !events.empty()) send_events();
    }
}

Frame::Frame(int definition_line, bool is_main) : parent(top), line(definition_line) {
    top = this;
    if (is_main && !started) connect();
}

Frame::~Frame() {
    send_changes();
    if (sending() && !events.empty()) send_events();
    top = parent;
}

// Each change names the line that ran last in this call, which is the line that made it.
void Frame::send_changes() {
    if (!sending()) return;
    for (Var* var = oldest; var; var = var->newer) {
        std::string value = var->now();
        if (var->sent && value == var->last) continue;
        events += "@variable_changed";
        add_field(std::to_string(line));
        add_field(var->name);
        add_field(value);
        events += '\n';
        var->last = std::move(value);
        var->sent = true;
    }
}

void line(int number) {
    Frame* frame = top;
    if (!sending()) {
        if (frame) frame->line = number;
        return;
    }
    if (frame) frame->send_changes();
    if (frame) frame->line = number;
    if (++lines_sent > line_limit) {
        events += "@lines_stopped";
        add_field(std::to_string(number));
        events += '\n';
        send_events();
        stopped = true;
        return;
    }
    events += "@line_started";
    add_field(std::to_string(number));
    events += '\n';
    send_events();
}

}  // namespace worlds
