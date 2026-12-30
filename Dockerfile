FROM alpine:3.24.3@sha256:be2656061b536c1883c4034790e21d0a09c5aaaf51968b89368a3c0371ea2c9a

RUN apk add --no-cache coreutils g++ libc-dev cmake make git boost-dev

# Build Catch as a library directly inside the Docker image
# since it takes a bit of time to compile it,this way we speed
# compilation of tests when running the test suite.
RUN git clone https://github.com/catchorg/Catch2.git --depth 1 --branch v3.4.0 && \
    cd Catch2 && \
    cmake -Bbuild -H. -DCMAKE_CXX_STANDARD=17 -DCATCH_BUILD_STATIC_LIBRARY=ON -DBUILD_TESTING=OFF -DCATCH_INSTALL_DOCS=OFF && \
    cmake --build build/ --target install && \
    cd .. && \
    rm -rf Catch2

# bin/build-program.sh rewrites a program's main.cpp with tree-sitter to trace its lines.
# tree-sitter has no wheel for Alpine's Python on every platform, so pip may build it, with the headers removed afterwards.
RUN apk add --no-cache python3 && \
    apk add --no-cache --virtual .tree-sitter-build python3-dev py3-pip && \
    pip install --no-cache-dir --break-system-packages tree-sitter==0.25.2 tree-sitter-cpp==0.23.1 && \
    apk del .tree-sitter-build

WORKDIR /opt/test-runner
COPY . .
RUN g++ -I ./include ./src/*.cpp -o ./bin/exercism_parser -lboost_system -lboost_json
RUN g++ -std=c++17 -O1 program-support/program_errors.cpp -o ./bin/program_errors -lboost_json && \
    g++ -std=c++17 -g -O1 -c program-support/crash_report.cpp -o program-support/crash_report.o
# g++ uses this precompiled header for the traced copy of main.cpp. It has debug information, so a build with -g or without can use it.
RUN g++ -std=c++17 -O1 -c program-support/trace/trace.cpp -o program-support/trace/trace.o && \
    g++ -std=c++17 -w -g program-support/trace/worlds_trace.hpp -o program-support/trace/worlds_trace.hpp.gch
ENTRYPOINT ["/opt/test-runner/bin/run.sh"]
