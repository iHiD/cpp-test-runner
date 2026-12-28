#!/usr/bin/env sh

# Synopsis:
# Build the program in a folder once, so bin/run-program.sh can run it any number of times.

# Arguments:
# $1: path to the folder that holds the program, with main.cpp as its entry file

# Output:
# The compiler's output, error output and exit code.
# The built program is left in the folder as `program`.
# Once the student's own code has compiled, the script builds the program again from a traced copy of main.cpp,
# which reports each line, each change to a variable and each print with its line.
# If that copy fails to build, `program` is the plain build.

# Example:
# ./bin/build-program.sh path/to/program/folder/

if [ -z "$1" ]; then
    echo "usage: ./bin/build-program.sh path/to/program/folder/" >&2
    exit 1
fi

if [ -n "${INTEROP_CALLS:-}" ]; then
    printf '@launched\ttests.results_per_test\ttests.task_ids\tprograms.stdout\tprograms.executed_lines\tprograms.stdout_per_line\n' > "${INTEROP_CALLS}"
fi

runner_dir=$(cd "$(dirname "$0")/.." && pwd)
trace_dir="${runner_dir}/program-support/trace"

cd "$1" || exit 1

if [ -e .program-is-traced ]; then rm .program-is-traced; fi

g++ -std=c++17 -Wall -Wextra -Wpedantic -o program ./*.cpp || exit $?

# The traced copy is built in a folder of its own, beside copies of the other files, so its includes find them.
# Its warnings would describe the tracer's code, so the student only sees the plain build's.
if [ -d .trace ]; then rm -r .trace; fi
mkdir .trace
for file in ./*; do
    if [ -f "${file}" ] && [ "${file}" != ./program ]; then cp "${file}" .trace/; fi
done
if python3 "${trace_dir}/rewrite.py" main.cpp > .trace/main.cpp &&
    g++ -std=c++17 -w -I "${trace_dir}" -o .trace/program .trace/*.cpp "${trace_dir}/trace.o" \
        -Wl,--wrap=printf,--wrap=vprintf,--wrap=puts,--wrap=putchar 2> /dev/null; then
    mv .trace/program program
    touch .program-is-traced
fi
rm -r .trace
exit 0
