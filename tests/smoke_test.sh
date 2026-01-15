#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-$ROOT_DIR/build-linux}"
CONFIG_FILE="${2:-$ROOT_DIR/config/sample.conf}"

cleanup() {
  [[ -n "${PX:-}" ]] && kill "$PX" >/dev/null 2>&1 || true
  [[ -n "${B1:-}" ]] && kill "$B1" >/dev/null 2>&1 || true
  [[ -n "${B2:-}" ]] && kill "$B2" >/dev/null 2>&1 || true
  [[ -n "${B3:-}" ]] && kill "$B3" >/dev/null 2>&1 || true
}

trap cleanup EXIT

"$BUILD_DIR/echo_backend" --port 9001 >/tmp/pulseproxy-backend1.log 2>&1 &
B1=$!
"$BUILD_DIR/echo_backend" --port 9002 >/tmp/pulseproxy-backend2.log 2>&1 &
B2=$!
"$BUILD_DIR/echo_backend" --port 9003 >/tmp/pulseproxy-backend3.log 2>&1 &
B3=$!
"$BUILD_DIR/pulseproxy" "$CONFIG_FILE" >/tmp/pulseproxy.log 2>&1 &
PX=$!

sleep 2

PAYLOAD="hello-through-proxy"
RESPONSE="$(printf '%s' "$PAYLOAD" | nc -N 127.0.0.1 7000)"

if [[ "$RESPONSE" != "$PAYLOAD" ]]; then
  echo "unexpected response: $RESPONSE" >&2
  cat /tmp/pulseproxy.log >&2
  exit 1
fi

kill -USR1 "$PX"
sleep 1
kill -TERM "$PX"
wait "$PX"

echo "response:$RESPONSE"
echo "proxy_log:"
cat /tmp/pulseproxy.log
