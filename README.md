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

`bin/build-program.sh` and `bin/run-program.sh` each start by sending one line on the calls pipe, which names the runner's features: `@launched`, then `tests.results_per_test`, `tests.task_ids` and `programs.stdout`, separated by tabs.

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
