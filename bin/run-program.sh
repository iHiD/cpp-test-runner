#!/usr/bin/env sh

# Synopsis:
# Run the program in a folder once, after bin/build-program.sh has built it.

# Arguments:
# $1: path to the folder that holds the program

# Environment:
# INTEROP_CALLS and INTEROP_REPLIES are the paths of two named pipes, set by the caller.
# The program inherits them, and its library uses them to talk to the caller.

# Output:
# The program's output, error output and exit code.
# If the program crashes, or throws an exception that nothing catches, the script also sends
# an error_raised event to the caller, then an error_frame_added event for each place in main.cpp that was running.

# Example:
# INTEROP_CALLS=/tmp/calls INTEROP_REPLIES=/tmp/replies ./bin/run-program.sh path/to/program/folder/

if [ -z "$1" ]; then
    echo "usage: ./bin/run-program.sh path/to/program/folder/" >&2
    exit 1
fi

# bin/build-program.sh leaves .program-is-traced beside a program built from the traced copy of main.cpp.
launched='@launched\ttests.results_per_test\ttests.task_ids\tprograms.stdout\tprograms.structured_errors'
if [ -e "$1/.program-is-traced" ]; then
    launched="${launched}\tprograms.executed_lines\tprograms.stdout_per_line"
fi

# The program inherits this open end of the calls pipe, so a caller that reads
# the pipe until it closes also reads the program's calls.
if [ -n "${INTEROP_CALLS:-}" ]; then
    exec 9> "${INTEROP_CALLS}"
    printf "${launched}\n" >&9
fi

runner_dir=$(cd "$(dirname "$0")/.." && pwd)

cd "$1" || exit 1

if [ ! -x program ]; then
    echo "$1 has no built program. Run bin/build-program.sh first." >&2
    exit 1
fi

crash_report=$(mktemp)
trap 'rm "${crash_report}"; exit 143' TERM

PROGRAM_CRASH_REPORT="${crash_report}" ./program
exit_code=$?

if [ -s "${crash_report}" ]; then
    "${runner_dir}/bin/program_errors" crash . "${crash_report}"
fi
rm "${crash_report}"
exit "${exit_code}"
