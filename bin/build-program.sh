#!/usr/bin/env sh

# Synopsis:
# Build the program in a folder once, so bin/run-program.sh can run it any number of times.

# Arguments:
# $1: path to the folder that holds the program, with main.cpp as its entry file

# Output:
# The compiler's output, error output and exit code.
# The built program is left in the folder as `program`.
# If the program doesn't compile, the script also sends an error_raised event to the caller for each error.

# Example:
# ./bin/build-program.sh path/to/program/folder/

if [ -z "$1" ]; then
    echo "usage: ./bin/build-program.sh path/to/program/folder/" >&2
    exit 1
fi

if [ -n "${INTEROP_CALLS:-}" ]; then
    printf '@launched\ttests.results_per_test\ttests.task_ids\tprograms.stdout\tprograms.structured_errors\n' > "${INTEROP_CALLS}"
fi

runner_dir=$(cd "$(dirname "$0")/.." && pwd)

cd "$1" || exit 1

# g++ writes a SARIF file for each source file, which lists the errors as data.
# The program is built without PIE, so bin/run-program.sh can look up the addresses in a crash report,
# and with assert's failure going through program-support/crash_report.cpp, which keeps the stack.
find . -maxdepth 1 -name '*.sarif' -delete
compiler_output=$(mktemp)
g++ -std=c++17 -Wall -Wextra -Wpedantic -g -no-pie -Wl,--wrap=__assert_fail -fdiagnostics-add-output=sarif \
    -o program ./*.cpp "${runner_dir}/program-support/crash_report.o" 2> "${compiler_output}"
exit_code=$?
cat "${compiler_output}" >&2

if [ "${exit_code}" -ne 0 ]; then
    "${runner_dir}/bin/program_errors" compile . "${compiler_output}"
fi
find . -maxdepth 1 -name '*.sarif' -delete
rm "${compiler_output}"
exit "${exit_code}"
