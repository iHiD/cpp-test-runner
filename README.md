# Exercism C++ Test Runner

Docker image used for automatic testing of the C++ track's exercises.

This test runner, much like the ones for other tracks, **must** respect the [specified interface][test-runner-interface].

Since the test runners are deployed as Docker images the [related specification][test-runner-docker] **must** be respected for the Dockerfile.

# Running tests

To run tests:

1. Open project's root in terminal
2. Run `./test.sh`

This will compile and run tests for all exercises in the `tests` folder, it will fail if the output file `result.json` is different from the expected one for the exercise.

If you want to run specific tests:

1. Open project's root in terminal
2. Run `./test.sh <EXERCISE_SLUG_1> <EXERCISE_SLUG_2>`

In both cases you can show more informations, like Docker output, by using the flag `-v` or `--verbose`.

# How it works

On the C++ track we use CMake for building the exercises and [Catch][catch-lib] as its test framework.

Catch can report the tests results in [JUnit][junit] formatted xml when enabled, we do so during the config step in `run.sh` by running the built executable with certain flags, when this is done a file `output.xml` is generated during build time.

This file is parsed with Python and the [junitparser][junitparser-lib] library in the `process.py` script that outputs a `results.json` file that respects the test runners specifications.

# Run a program

A caller that runs one program several times builds it once, so building and running are two scripts.

`./bin/build-program.sh <program-dir>` builds every `.cpp` file in that folder into one program with `g++`, and leaves it in the folder as `program`.
Its output, error output and exit code are the compiler's, so a program that doesn't compile gives an exit code other than 0.

`./bin/run-program.sh <program-dir>` runs that program once.
The caller sets `INTEROP_CALLS` and `INTEROP_REPLIES` to the paths of two named pipes before it starts the script.
The program inherits them, and its library uses them to send each call to the caller and read the reply.
The program's output, error output and exit code are its own.

`bin/build-program.sh` and `bin/run-program.sh` each start by sending one line on the calls pipe, which names the runner's features: `@launched`, then `tests.results_per_test`, `tests.task_ids`, `programs.stdout`, `programs.structured_errors`, `programs.executed_lines` and `programs.stdout_per_line`, separated by tabs.

## Errors (`programs.structured_errors`)

When the program doesn't compile, `bin/build-program.sh` sends an `@error_raised` event for each error.
When the program crashes, `bin/run-program.sh` sends one.
The event's fields are the kind, the line, the type and the message, then pairs of a name and a value.
Each field is escaped, so a tab is written `\t`, a new line `\n` and a backslash `\\`.

| Field | Compile error | Crash |
|---|---|---|
| kind | `compile` | `runtime` |
| line | The line g++ names | The innermost line of `main.cpp` that was running, or empty |
| type | Empty | The exception's type, such as `std::invalid_argument`, or the signal, such as `SIGSEGV` |
| message | g++'s message | The exception's `what()`, the signal's description or the assertion that failed |
| `file` | The file g++ names | `main.cpp`, when the line is known |
| `start_column`, `end_line`, `end_column` | Where g++ marks the error, counted from 1, with the end column the last one marked | Not sent |
| `raw` | The text g++ printed for this error, which still goes to the error output | Not sent |

After a crash, the script sends an `@error_frame_added` event for each place in `main.cpp` that was running, innermost first.
Its fields are the line, the file and the function.

```
@error_raised	compile	3		'jump' was not declared in this scope	file	main.cpp	start_column	5	end_line	3	end_column	8	raw	./main.cpp:3:5: error: ...
@error_raised	compile	4		invalid operands of types 'const char [4]' and 'int' to binary 'operator*'	file	main.cpp	start_column	23	end_line	4	end_column	23	raw	./main.cpp:4:23: error: ...
```

```
@error_raised	runtime	8	std::invalid_argument	parts must not be zero	file	main.cpp
@error_frame_added	8	main.cpp	divide
@error_frame_added	14	main.cpp	share
@error_frame_added	20	main.cpp	main
```

g++ writes each compile error as data in a SARIF file, which `bin/program_errors` reads.
It is built in the image from [program-support/program_errors.cpp](program-support/program_errors.cpp).
If the build fails with no error in those files, such as when linking fails, the script sends one error with an empty line and the compiler's whole output as its message.

To find where a program crashed, the build links in [program-support/crash_report.cpp](program-support/crash_report.cpp), and builds with debug information and without PIE.
When an exception reaches `std::terminate`, or an `assert` fails, it keeps the stack and what went wrong.
When the program receives `SIGSEGV`, `SIGBUS`, `SIGFPE`, `SIGILL` or `SIGABRT`, it writes the signal, the exception or assertion, and the addresses on the stack to a file, then dies of the same signal.
`bin/run-program.sh` then looks the addresses up with `addr2line`.
A program that calls `abort` itself has a stack that ends in the C library, so its error has the signal and no line.
A program that the caller stops, or that its library stops after a failed call, sends no error.

## Lines and variables

Once the student's code has compiled, `bin/build-program.sh` builds the program again from a traced copy of `main.cpp`.
`program-support/trace/rewrite.py` writes the copy with tree-sitter, and keeps every statement on its own line.
It puts a call to `worlds::line(N)` before each statement, and a watcher after each declaration of a local variable.
Each function starts with a `worlds::Frame`, which also watches the parameters.
`program-support/trace/trace.cpp` sends the events on the calls pipe.

- Before each line, the program sends `@variable_changed` for each watched variable whose value has changed since the last line, then `@line_started`.
  So a change made through a reference, or by a call such as `v.push_back(4)`, is sent too.
- A change made by the last line of a block or a function is sent when the block ends or the function returns.
- A `for` or `while` line is sent each time its condition is checked, and a range `for` line on each pass.
- Values are text: a string quoted as in C++, a container as `{1, 2}`, a map as `{"a": 1}`, and a struct or class defined in `main.cpp` as `Robot{moves: 1}`.
  A value of any other type shows as `?`, unless `<<` can print it.
- After 10,000 lines the program sends `@lines_stopped` and carries on untraced.

## Prints

The traced program also sends each print with the line that printed it.

- `std::cout` writes through a stream buffer in `program-support/trace/trace.cpp`, which sends `@stdout_written` with the line that is running.
- The traced build links with `--wrap` for `printf`, `vprintf`, `puts` and `putchar`, so those prints are sent the same way.
- Text is sent at each new line, at each flush, and before the next line starts, so `std::cout << "Hello " << name << "\n"` is one event.
  If a print calls a function that prints, as in `std::cout << "Start: " << greet()`, the text before the call is sent first, on the caller's line.
- Every print still reaches stdout, and the engine cuts the sent text out of it.
- Prints are still sent after `@lines_stopped`.

Writes to `std::cerr`, writes through other C functions such as `fprintf(stdout, ...)`, and every print when the traced build fails reach stdout with no line.
Text with no new line that comes just before a world call on the same line is sent after the call.

Only `main.cpp` is traced, and only once `main` starts.
A member changed inside a method shows up when the caller's line ends, as a change to the variable that holds the object.
If the traced copy doesn't compile, `program` is the plain build, and `bin/run-program.sh` leaves `programs.executed_lines` out of `@launched`.

`./bin/run-tests-in-docker.sh` also runs `bin/run-program-tests.sh`, which builds and runs the programs in `program-tests/` with a stand-in for the caller.

# The client-side runner

The same `bin/run.sh` also runs in the browser, on a wasm kernel that provides a real Linux userland.
There is no second implementation: the kernel's sysroot carries bash, clang, cmake, make, boost and Catch2, this repo's `bin/run.sh` and `bin/exercism_parser` are untarred into `/opt/test-runner`, and `run.sh` is executed exactly as the Docker image runs it.

`clientside.json` is everything this track says about that:

| Key | Meaning |
| --- | --- |
| `sysroot` | which published sysroot to run on: its version, and an id to tell rebuilds of the same version apart |
| `kernel` | which kernel build to run on |
| `timeout` | seconds a single run may take before the worker is killed |
| `env` | environment variables this track needs on top of the sysroot's own |
| `precompile` | binaries to compile at boot rather than on first use |

Kernels and sysroots are published from [exercism/clientside-tooling][tooling].

Unlike the rest of `bin/`, `exercism_parser` is compiled, and the kernel's binaries are wasm modules linked against the sysroot's own libc.
So it is built inside the kernel, by the sysroot's clang, and copied back out:

```bash
./bin/build-clientside-parser.sh <kernel-dir> <sysroot-dir> <boot.json>
./bin/build-clientside-tarball.sh test-runner.tar
```

The first needs node, `playwright` (see `.github/clientside/run-in-kernel.mjs`) and binaryen's `wasm-opt`.
The second needs GNU tar, because the archive has to be byte-identical between runs: the published path is derived from its hash.

Publishing happens in `.github/workflows/publish-clientside.yml`. While the browser runner is switched off, it runs only when started by hand, and CI doesn't run the suite in the browser.
It builds the parser, runs the test suite in the kernel against the tarball, and only then publishes that tarball.

[tooling]: https://github.com/exercism/clientside-tooling
[test-runner-interface]: https://exercism.org/docs/building/tooling/test-runners/interface
[test-runner-docker]: https://exercism.org/docs/building/tooling/test-runners/docker
[cmake]: https://cmake.org/
[catch-lib]: https://github.com/catchorg/Catch2
[junit]: https://junit.org/junit5/
[junitparser-lib]: https://github.com/gastlygem/junitparser
