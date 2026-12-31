FROM python:3.12-slim AS backend
COPY backend_servers/server.py /demo/server.py
USER 65534

FROM ubuntu:24.04 AS testbase
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake nlohmann-json3-dev libgtest-dev python3
WORKDIR /src
COPY CMakeLists.txt .
COPY include include
COPY src src
COPY tests tests
COPY config config

FROM testbase AS benchmark
RUN apt-get update && apt-get install -y --no-install-recommends apache2-utils
COPY backend_servers/server.py backend_servers/server.py
COPY benchmarks/run.py benchmarks/run.py
ARG BENCHMARK_BUILD_TYPE=Debug
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE="${BENCHMARK_BUILD_TYPE}" -DBUILD_TESTING=OFF \
    && cmake --build build --target netroute --parallel 2
USER 65534
CMD ["python3", "benchmarks/run.py"]

FROM testbase AS build
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j2 && ctest --test-dir build --output-on-failure

FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends libstdc++6 \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY --from=build /src/build/netroute /src/build/router ./
COPY config config
USER 65534
CMD ["./netroute", "config/docker.json"]
