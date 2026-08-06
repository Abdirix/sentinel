#!/usr/bin/env bash
# Run Vivado synthesis for the Sentinel FPGA top level.
set -euo pipefail

project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
vivado_bin="${VIVADO:-vivado}"
fpga_part="${FPGA_PART:-xc7a100tcsg324-1}"
fpga_out_dir="${FPGA_OUT_DIR:-${project_root}/build/fpga}"

if ! command -v "${vivado_bin}" >/dev/null 2>&1; then
  echo "[ERROR] Vivado not found ('${vivado_bin}'). Install Vivado or set" >&2
  echo "        VIVADO=/path/to/vivado. Vivado comes from the host's" >&2
  echo "        xilinx-fhs command, not from the Nix dev shell." >&2
  exit 127
fi

mkdir -p "${fpga_out_dir}"

exec "${vivado_bin}" -mode batch -notrace \
  -source "${project_root}/scripts/synth.tcl" \
  -tclargs -part "${fpga_part}" -top sentinel_top -out "${fpga_out_dir}"
