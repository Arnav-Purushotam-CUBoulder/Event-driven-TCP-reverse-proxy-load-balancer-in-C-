FROM ubuntu:24.04 AS build

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    cmake \
    ca-certificates \
 && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY . .

RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
 && cmake --build build --config Release -j"$(nproc)"

FROM ubuntu:24.04 AS runtime

RUN apt-get update && apt-get install -y --no-install-recommends \
    libstdc++6 \
    ca-certificates \
 && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY --from=build /app/build/pulseproxy /app/bin/pulseproxy
COPY --from=build /app/build/echo_backend /app/bin/echo_backend
COPY --from=build /app/build/load_generator /app/bin/load_generator
COPY --from=build /app/build/threaded_echo_server /app/bin/threaded_echo_server
COPY config /app/config

CMD ["/app/bin/pulseproxy", "/app/config/docker-proxy.conf"]
