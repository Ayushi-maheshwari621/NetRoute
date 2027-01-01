FROM python:3.12-slim-bookworm AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake nlohmann-json3-dev libgtest-dev python3
WORKDIR /src
COPY CMakeLists.txt .
COPY include include
COPY src src
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
    && cmake --build build --target netroute router --parallel 2

FROM python:3.12-slim-bookworm
RUN apt-get update && apt-get install -y --no-install-recommends libstdc++6 && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY --from=build /src/build/netroute .
COPY --from=build /src/build/router .
COPY backend_servers/server.py config/servers.json config/topology.json deploy/start.py deploy/dashboard.py ./
COPY deploy/web web
USER 65534
CMD ["python3", "-u", "start.py"]
