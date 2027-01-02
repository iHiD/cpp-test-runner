// Sends the line tracer's events to the caller, on the calls pipe named by INTEROP_CALLS.
// bin/build-program.sh links this into the traced copy of the program only.
//
// It also sends each print with the line that is running, from std::cout and from printf, puts and putchar,
// and still writes the print to stdout. The engine cuts the sent prints out of stdout.
//
// The interop layer writes world calls to the same pipe through its own stream, and flushes each one.
// This file writes each line's events with one write, so the two never interleave.

#include "worlds_trace.hpp"

#include <cerrno>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <iostream>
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
// Prints are still sent after the line limit, with the line that the tracer keeps track of.
bool printing() { return started && pipe_fd >= 0; }

// The text printed on the current line since its last new line, so `std::cout << "a" << b << "\n"` is one event.
std::string pending;
int pending_line = 0;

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

void add_pending() {
    if (pending.empty()) return;
    events += "@stdout_written";
    add_field(std::to_string(pending_line));
    add_field(pending);
    events += '\n';
    pending.clear();
}

void send_pending() {
    add_pending();
    if (!events.empty()) send_events();
}

int current_line() { return top ? top->line : 0; }

// Adds printed text to the pending print. A new line, or text from another line, sends what is pending first.
void printed(const char* text, size_t length) {
    if (!printing() || length == 0) return;
    int line = current_line();
    if (!pending.empty() && line != pending_line) send_pending();
    pending_line = line;
    pending.append(text, length);
    if (text[length - 1] == '\n') send_pending();
}

// A program that crashes loses what stdio still holds, and the engine keeps all of stdout if a sent print is missing
// from it. So each line of text that has been sent is also flushed to stdout.
bool flush_after(const char* text, size_t length) { return printing() && length > 0 && text[length - 1] == '\n'; }

// std::cout writes through this, and it passes everything on to the stream buffer it replaced.
struct LineBuffer : std::streambuf {
    std::streambuf* original;
    explicit LineBuffer(std::streambuf* original) : original(original) {}
    int overflow(int c) override {
        if (c == traits_type::eof()) return traits_type::not_eof(c);
        char ch = static_cast<char>(c);
        printed(&ch, 1);
        int result = original->sputc(ch);
        if (flush_after(&ch, 1)) original->pubsync();
        return result;
    }
    std::streamsize xsputn(const char* text, std::streamsize length) override {
        printed(text, static_cast<size_t>(length));
        std::streamsize result = original->sputn(text, length);
        if (flush_after(text, static_cast<size_t>(length))) original->pubsync();
        return result;
    }
    int sync() override {
        if (printing()) send_pending();
        return original->pubsync();
    }
};

// The stream buffer is never destroyed, because std::cout can still be flushed after static objects are.
struct InstallLineBuffer {
    InstallLineBuffer() { std::cout.rdbuf(new LineBuffer(std::cout.rdbuf())); }
    ~InstallLineBuffer() {
        if (printing()) send_pending();
    }
} install_line_buffer;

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
    add_pending();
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
        if (printing() && !pending.empty()) send_pending();
        if (frame) frame->line = number;
        return;
    }
    add_pending();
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

// bin/build-program.sh links the traced program with --wrap for each of these, so a call to printf calls __wrap_printf.
// gcc turns some calls to printf into puts or putchar, so those are wrapped too.
extern "C" {

int __wrap_vprintf(const char* format, va_list arguments);

int __wrap_printf(const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    int length = __wrap_vprintf(format, arguments);
    va_end(arguments);
    return length;
}

int __wrap_vprintf(const char* format, va_list arguments) {
    va_list copy;
    va_copy(copy, arguments);
    char small[256];
    int length = std::vsnprintf(small, sizeof small, format, copy);
    va_end(copy);
    if (length < 0) return length;
    std::string text(static_cast<size_t>(length), '\0');
    if (static_cast<size_t>(length) < sizeof small) {
        text.assign(small, static_cast<size_t>(length));
    } else {
        std::vsnprintf(text.data(), text.size() + 1, format, arguments);
    }
    worlds::printed(text.data(), text.size());
    int written = static_cast<int>(std::fwrite(text.data(), 1, text.size(), stdout));
    if (worlds::flush_after(text.data(), text.size())) std::fflush(stdout);
    return written;
}

int __wrap_puts(const char* text) {
    std::string line = std::string(text) + "\n";
    worlds::printed(line.data(), line.size());
    int result = std::fputs(line.c_str(), stdout) < 0 ? EOF : 1;
    if (worlds::flush_after(line.data(), line.size())) std::fflush(stdout);
    return result;
}

int __wrap_putchar(int c) {
    char ch = static_cast<char>(c);
    worlds::printed(&ch, 1);
    int result = std::fputc(c, stdout);
    if (worlds::flush_after(&ch, 1)) std::fflush(stdout);
    return result;
}

}
