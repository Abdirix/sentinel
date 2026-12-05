#!/usr/bin/env bash
set -euo pipefail

simulator="$1"
host="$2"
tap_name="sentinel0"

"${simulator}" --tap "${tap_name}" --once &
simulator_pid=$!
trap 'kill "${simulator_pid}" 2>/dev/null || true' EXIT

for _ in $(seq 1 100); do
  if ip link show "${tap_name}" >/dev/null 2>&1; then
    break
  fi
  sleep 0.02
done

if ! ip link show "${tap_name}" >/dev/null 2>&1; then
  echo "[FAIL] simulator did not create ${tap_name}" >&2
  exit 1
fi

"${host}" --interface "${tap_name}" --timeout-ms 2000
wait "${simulator_pid}"
trap - EXIT
