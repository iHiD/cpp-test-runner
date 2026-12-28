// The line tracer that program-support/trace/rewrite.py adds to a traced copy of main.cpp.
// trace.cpp sends the events. This header holds what has to be a template: showing a value of any type.
#pragma once

#include <charconv>
#include <cstddef>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace worlds {

template <class T, class = void> struct streamable : std::false_type {};
template <class T>
struct streamable<T, std::void_t<decltype(std::declval<std::ostream&>() << std::declval<const T&>())>> : std::true_type {};

template <class T, class = void> struct iterable : std::false_type {};
template <class T>
struct iterable<T, std::void_t<decltype(std::begin(std::declval<const T&>())), decltype(std::end(std::declval<const T&>()))>>
    : std::true_type {};

// rewrite.py gives each of the student's classes a worlds_describe friend, found by argument-dependent lookup.
template <class T, class = void> struct describable : std::false_type {};
template <class T>
struct describable<T, std::void_t<decltype(worlds_describe(std::declval<const T&>()))>> : std::true_type {};

template <class T, class = void> struct is_pair : std::false_type {};
template <class T>
struct is_pair<T, std::void_t<decltype(std::declval<T>().first), decltype(std::declval<T>().second)>> : std::true_type {};

template <class T, class = void> struct is_map : std::false_type {};
template <class T> struct is_map<T, std::void_t<typename T::key_type, typename T::mapped_type>> : std::true_type {};

std::string quote(std::string_view text, char mark);
std::string number(double value);

template <class T> std::string show(const T& value) {
    using V = std::remove_cv_t<T>;
    if constexpr (std::is_same_v<V, std::string> || std::is_same_v<V, std::string_view>) {
        return quote(value, '"');
    } else if constexpr (std::is_same_v<V, const char*> || std::is_same_v<V, char*>) {
        return value ? quote(value, '"') : "nullptr";
    } else if constexpr (std::is_array_v<V> && std::is_same_v<std::remove_cv_t<std::remove_extent_t<V>>, char>) {
        return quote(std::string_view(value), '"');
    } else if constexpr (std::is_same_v<V, bool>) {
        return value ? "true" : "false";
    } else if constexpr (std::is_same_v<V, char>) {
        return quote(std::string_view(&value, 1), '\'');
    } else if constexpr (std::is_floating_point_v<V>) {
        return number(static_cast<double>(value));
    } else if constexpr (std::is_integral_v<V>) {
        // A signed or unsigned char would print as a character.
        return std::to_string(+value);
    } else if constexpr (std::is_enum_v<V>) {
        return std::to_string(static_cast<std::underlying_type_t<V>>(value));
    } else if constexpr (std::is_null_pointer_v<V>) {
        return "nullptr";
    } else if constexpr (is_pair<V>::value) {
        return "{" + show(value.first) + ", " + show(value.second) + "}";
    } else if constexpr (iterable<V>::value) {
        std::string out = "{";
        bool first = true;
        for (const auto& element : value) {
            out += first ? "" : ", ";
            if constexpr (is_map<V>::value)
                out += show(element.first) + ": " + show(element.second);
            else
                out += show(element);
            first = false;
        }
        return out + "}";
    } else if constexpr (describable<V>::value) {
        return worlds_describe(value);
    } else if constexpr (std::is_pointer_v<V> && streamable<V>::value) {
        if (!value) return "nullptr";
        std::ostringstream out;
        out << static_cast<const void*>(value);
        return out.str();
    } else if constexpr (streamable<V>::value) {
        std::ostringstream out;
        out << value;
        return out.str();
    } else {
        return "?";
    }
}

struct Frame;

// One watched variable. The tracer compares its value at each line with the last value it sent.
struct Var {
    const char* name;
    std::string last;
    bool sent = false;
    // A frame's variables are a list in the order they were declared. They leave in the reverse order.
    Var* older = nullptr;
    Var* newer = nullptr;
    Frame* frame;
    explicit Var(const char* name);
    Var(const Var&) = delete;
    virtual ~Var() = default;
    virtual std::string now() const = 0;
    // Sends the changes made by the scope's last line, and stops watching. Called by ~Watch, while now() still works.
    void leave();
};

// One running call of a function. Its destructor sends the changes made by the function's last line,
// and gives the line back to the caller, so a print on the caller's line after the call shows that line.
struct Frame {
    Frame* parent;
    Var* oldest = nullptr;
    Var* newest = nullptr;
    int line;
    explicit Frame(int definition_line, bool is_main = false);
    Frame(const Frame&) = delete;
    ~Frame();
    void send_changes();
};

template <class T> struct Watch : Var {
    const T& value;
    Watch(const char* name, const T& value, bool quietly) : Var(name), value(value) {
        if (quietly) {
            last = now();
            sent = true;
        }
    }
    ~Watch() override { leave(); }
    std::string now() const override { return show(value); }
};

template <class T> Watch<T> watch(const char* name, const T& value) { return Watch<T>(name, value, false); }

// For a number declared with no value. Its first value is whatever was in memory, so only a change is sent.
template <class T> Watch<T> watch_quietly(const char* name, const T& value) { return Watch<T>(name, value, true); }

void line(int number);

}  // namespace worlds
