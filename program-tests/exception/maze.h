#pragma once

#include <string>

#include "interop.h"

// Each function's last parameter fills itself in with the line of the code that calls it.

inline void move(interop::Caller at = interop::Caller::here()) {
    interop::exec("move", at, {});
}

inline void turn_left(interop::Caller at = interop::Caller::here()) {
    interop::exec("turn_left", at, {});
}

inline void turn_right(interop::Caller at = interop::Caller::here()) {
    interop::exec("turn_right", at, {});
}

inline bool can_move(interop::Caller at = interop::Caller::here()) {
    return interop::exec("can_move", at, {}) == "true";
}

inline bool can_turn_left(interop::Caller at = interop::Caller::here()) {
    return interop::exec("can_turn_left", at, {}) == "true";
}

inline bool can_turn_right(interop::Caller at = interop::Caller::here()) {
    return interop::exec("can_turn_right", at, {}) == "true";
}
