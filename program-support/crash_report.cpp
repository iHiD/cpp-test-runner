// Linked into every program that bin/build-program.sh builds.
// When the program crashes, this writes the signal, the exception that wasn't caught or the
// assertion that failed (if any), and the addresses on the stack to the file named by PROGRAM_CRASH_REPORT,
// so bin/run-program.sh can say where it crashed.
// The program then dies of the same signal, so its exit code and error output are unchanged.

#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cxxabi.h>
#include <exception>
#include <fcntl.h>
#include <string>
#include <typeinfo>
#include <unistd.h>
#include <unwind.h>

namespace {

constexpr int max_frames = 100;
constexpr int crash_signals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};

const char *report_path;
int report_fd = -1;
int frames;
uintptr_t thrown_from[max_frames];
int thrown_frames;
char alternate_stack[64 * 1024];
std::string exception_type;
std::string exception_message;
std::terminate_handler previous_terminate;

void write_bytes(const char *bytes, size_t length)
{
    if (write(report_fd, bytes, length) < 0)
        return;
}

void write_number(uintptr_t value)
{
    char digits[2 + 2 * sizeof value + 1];
    int length = 0;
    digits[length++] = '0';
    digits[length++] = 'x';
    for (int shift = static_cast<int>(8 * sizeof value) - 4; shift >= 0; shift -= 4)
        digits[length++] = "0123456789abcdef"[(value >> shift) & 15];
    digits[length++] = '\n';
    write_bytes(digits, length);
}

uintptr_t frame_address(_Unwind_Context *context)
{
    int before = 0;
    uintptr_t address = _Unwind_GetIPInfo(context, &before);
    // A return address points after the call, so step back into the call itself.
    return !before && address > 0 ? address - 1 : address;
}

_Unwind_Reason_Code write_frame(_Unwind_Context *context, void *)
{
    write_number(frame_address(context));
    return ++frames < max_frames ? _URC_NO_REASON : _URC_END_OF_STACK;
}

_Unwind_Reason_Code keep_frame(_Unwind_Context *context, void *)
{
    thrown_from[thrown_frames] = frame_address(context);
    return ++thrown_frames < max_frames ? _URC_NO_REASON : _URC_END_OF_STACK;
}

// The report keeps one value on each line, so a new line in a message is written as \n.
std::string one_line(const std::string &text)
{
    std::string line;
    for (char c : text) {
        if (c == '\\')
            line += "\\\\";
        else if (c == '\n')
            line += "\\n";
        else
            line += c;
    }
    return line + "\n";
}

void report_crash(int signal_number)
{
    report_fd = open(report_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (report_fd >= 0) {
        write_number(static_cast<uintptr_t>(signal_number));
        write_bytes(exception_type.data(), exception_type.size());
        write_bytes(exception_message.data(), exception_message.size());
        // The C library's abort has no unwind information, so the stack of an exception or an assertion
        // is the one kept when the exception reached std::terminate or the assertion failed.
        if (thrown_frames > 0) {
            for (int i = 0; i < thrown_frames; i++)
                write_number(thrown_from[i]);
        } else {
            _Unwind_Backtrace(write_frame, nullptr);
        }
        close(report_fd);
    }
    std::signal(signal_number, SIG_DFL);
    std::raise(signal_number);
}

void record_exception()
{
    if (const std::type_info *type = abi::__cxa_current_exception_type()) {
        int status = 0;
        char *name = abi::__cxa_demangle(type->name(), nullptr, nullptr, &status);
        exception_type = one_line(status == 0 ? name : type->name());
        std::free(name);
        try {
            throw;
        } catch (const std::exception &exception) {
            exception_message = one_line(exception.what());
        } catch (...) {
        }
    }
    _Unwind_Backtrace(keep_frame, nullptr);
    exception_type = exception_type.empty() ? "\n" : exception_type;
    exception_message = exception_message.empty() ? "\n" : exception_message;
    previous_terminate();
}

}

// bin/build-program.sh links with --wrap=__assert_fail, so assert calls this first.
extern "C" [[noreturn]] void __real___assert_fail(const char *assertion, const char *file, int line, const char *function);

extern "C" [[noreturn]] void __wrap___assert_fail(const char *assertion, const char *file, int line, const char *function)
{
    if (report_path) {
        exception_type = one_line("SIGABRT");
        exception_message = one_line(std::string("Assertion failed: ") + assertion);
        _Unwind_Backtrace(keep_frame, nullptr);
    }
    __real___assert_fail(assertion, file, line, function);
}

namespace {

struct CrashReport {
    CrashReport()
    {
        report_path = std::getenv("PROGRAM_CRASH_REPORT");
        if (!report_path)
            return;
        exception_type = "\n";
        exception_message = "\n";
        previous_terminate = std::set_terminate(record_exception);

        // A stack of its own lets the handler run when the program has run out of stack.
        stack_t stack{};
        stack.ss_sp = alternate_stack;
        stack.ss_size = sizeof alternate_stack;
        sigaltstack(&stack, nullptr);

        struct sigaction action {};
        action.sa_handler = report_crash;
        action.sa_flags = SA_ONSTACK | SA_RESETHAND;
        sigemptyset(&action.sa_mask);
        for (int crash_signal : crash_signals)
            sigaction(crash_signal, &action, nullptr);
    }
} crash_report;

}
