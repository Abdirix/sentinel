#!/usr/bin/env bash
set -euo pipefail

project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${project_root}/build"

cmake -S "${project_root}" -B "${build_dir}" -G Ninja
cmake --build "${build_dir}"

if [[ ! -c /dev/net/tun ]]; then
  echo "[SKIP] /dev/net/tun is not available on this host" >&2
  exit 77
fi

exec unshare --user --map-root-user --net \
  "${project_root}/scripts/tap_namespace.sh" \
  "${build_dir}/sim/sentinel-sim" \
  "${build_dir}/sentinel-host"
