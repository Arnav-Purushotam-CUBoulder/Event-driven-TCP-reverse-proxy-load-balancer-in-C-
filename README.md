# PulseProxy

`PulseProxy` is a Linux-first, event-driven Layer 4 TCP reverse proxy / load balancer in modern C++ built around nonblocking sockets and `epoll`.

It is intentionally small enough to understand end-to-end, but deep enough to discuss real systems topics in interviews:

- nonblocking accept / connect / read / write
- `epoll`-driven readiness handling
- round robin and least-connections routing
- connection state machines with partial I/O and backpressure
- periodic health checks
- per-backend traffic metrics
- idle timeouts, graceful shutdown, config reload, and optional per-IP connection rate limiting

## Features

- `epoll` reactor with a single-threaded event loop
- nonblocking client accept and backend connect
- bidirectional TCP forwarding with half-close handling
- load balancing strategies:
  - `round_robin`
  - `least_connections`
- config-file-driven backend pool
- backend health probes with automatic unhealthy marking on failures
- metrics for:
  - active sessions
  - bytes client -> backend
  - bytes backend -> client
  - per-backend connection counts, traffic, and health probe results
- signal handling:
  - `SIGINT` / `SIGTERM`: graceful shutdown
  - `SIGHUP`: hot reload backend config
  - `SIGUSR1`: immediate metrics dump
- simple fixed-window rate limiting for new connections per client IP
- benchmarking helpers and demo echo servers

## Repository Layout

```text
include/pulseproxy/
  config/    config parsing and schema
  lb/        backend pool and balancing state
  metrics/   counters and formatted metrics output
  net/       socket helpers and byte buffer
  proxy/     session state machine and proxy server
  reactor/   epoll wrapper
src/
bench/       echo backends, threaded baseline, load generator
config/      sample configs
```

## Build

This project targets Linux because it uses `epoll`.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

## Run

```bash
./build/echo_backend --port 9001 &
./build/echo_backend --port 9002 &
./build/echo_backend --port 9003 &
./build/pulseproxy config/sample.conf
```

Then point any TCP client at `127.0.0.1:7000`.

Example quick check:

```bash
printf 'hello\n' | nc 127.0.0.1 7000
```

## Config Format

```ini
listen_host = 0.0.0.0
listen_port = 7000
strategy = least_connections
idle_timeout_ms = 30000
health_check_interval_ms = 5000
health_check_timeout_ms = 1000
metrics_log_interval_ms = 5000
max_new_connections_per_minute_per_ip = 600

backend = 127.0.0.1:9001
backend = 127.0.0.1:9002
backend = 127.0.0.1:9003
```

Supported keys:

- `listen_host`
- `listen_port`
- `listen_backlog`
- `strategy`
- `max_events`
- `max_pending_bytes_per_direction`
- `idle_timeout_ms`
- `shutdown_grace_period_ms`
- `health_check_interval_ms`
- `health_check_timeout_ms`
- `metrics_log_interval_ms`
- `max_new_connections_per_minute_per_ip`
- `reuse_port`
- `tcp_nodelay`
- `backend`
- `backends`

## Signals

- `SIGINT` / `SIGTERM`: stop accepting new connections and drain active sessions until the shutdown grace period expires
- `SIGHUP`: reload backend list and runtime knobs from the config file
- `SIGUSR1`: print metrics immediately

## Demo With Docker

```bash
docker compose up --build
```

This launches three echo backends and the proxy on `localhost:7000`.

## Benchmark Helpers

Run the proxy and backends, then:

```bash
./build/load_generator --host 127.0.0.1 --port 7000 --threads 8 --requests 4000 --payload-bytes 256
```

For a baseline thread-per-connection echo server:

```bash
./build/threaded_echo_server --port 9100
./build/load_generator --host 127.0.0.1 --port 9100 --threads 8 --requests 4000 --payload-bytes 256
```

Smoke test after a Linux build:

```bash
bash tests/smoke_test.sh
```

## Resume-Ready Summary

Built a high-performance C++ TCP reverse proxy/load balancer using nonblocking sockets and `epoll`, supporting concurrent forwarding, round robin and least-connections routing, backend health checks, idle timeouts, per-backend traffic metrics, and graceful shutdown.
