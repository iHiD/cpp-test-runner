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

# Each file is compiled on its own, so the traced build below can reuse every object but main.cpp's.
# The other files compile in the background while main.cpp compiles and is traced.
if [ -d .build ]; then rm -r .build; fi
mkdir .build
compile() {
    g++ -std=c++17 -Wall -Wextra -Wpedantic -c "./$1" -o ".build/${1%.cpp}.o"
}
(
    status=0
    for file in *.cpp; do
        if [ "${file}" != main.cpp ]; then compile "${file}" || status=1; fi
    done
    exit "${status}"
) 2> .build/others-output &
others=$!
compile main.cpp 2> .build/main-output
main_exit_code=$?

# The traced copy is written beside copies of the other files, so its includes find them.
# Its warnings would describe the tracer's code, so the student only sees the plain build's.
# Its first line includes worlds_trace.hpp, which the Dockerfile has precompiled.
traced=false
if [ "${main_exit_code}" -eq 0 ]; then
    mkdir .build/trace
    for file in ./*; do
        if [ -f "${file}" ] && [ "${file}" != ./program ]; then cp "${file}" .build/trace/; fi
    done
    if python3 "${trace_dir}/rewrite.py" main.cpp > .build/trace/main.cpp &&
        g++ -std=c++17 -w -I "${trace_dir}" -c .build/trace/main.cpp -o .build/trace/main.o 2> /dev/null; then
        traced=true
    fi
fi

wait "${others}"
others_exit_code=$?
cat .build/others-output .build/main-output >&2

exit_code=1
if [ "${main_exit_code}" -eq 0 ] && [ "${others_exit_code}" -eq 0 ]; then
    others_objects=$(find .build -maxdepth 1 -name '*.o' ! -name main.o)
    # shellcheck disable=SC2086
    g++ -o program .build/main.o ${others_objects}
    exit_code=$?
fi
# shellcheck disable=SC2086
if [ "${exit_code}" -eq 0 ] && [ "${traced}" = true ] &&
    g++ -o .build/trace/program .build/trace/main.o ${others_objects} "${trace_dir}/trace.o" \
        -Wl,--wrap=printf,--wrap=vprintf,--wrap=puts,--wrap=putchar 2> /dev/null; then
    mv .build/trace/program program
    touch .program-is-traced
fi
rm -r .build
exit "${exit_code}"
