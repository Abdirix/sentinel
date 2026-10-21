#!/usr/bin/env bash
# Run Vivado synthesis for the Sentinel FPGA top level.
set -euo pipefail

project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

usage() {
  cat <<'EOF'
Usage: scripts/build_fpga.sh [--help]

Run Vivado in batch mode through scripts/synth.tcl. The checkpoint and timing /
utilization reports are written to the output directory (default: build/fpga).

Environment variables:
  VIVADO        Vivado executable                  (default: vivado)
  FPGA_PART     Target Xilinx part                 (default: xc7a100tcsg324-1)
  FPGA_OUT_DIR  Output directory                   (default: <repo>/build/fpga)

Vivado is provided by the host's xilinx-fhs command, not by the Nix dev shell.
EOF
}

case "${1:-}" in
  -h|--help)
    usage
    exit 0
    ;;
  "")
    ;;
  *)
    echo "[ERROR] unexpected argument: $1" >&2
    usage >&2
    exit 2
    ;;
esac

vivado_bin="${VIVADO:-vivado}"
fpga_part="${FPGA_PART:-xc7a100tcsg324-1}"
fpga_out_dir="${FPGA_OUT_DIR:-${project_root}/build/fpga}"

if [[ -z "${fpga_part}" || -z "${fpga_out_dir}" ]]; then
  echo "[ERROR] FPGA_PART and FPGA_OUT_DIR must be non-empty" >&2
  exit 2
fi

if ! command -v "${vivado_bin}" >/dev/null 2>&1; then
  echo "[ERROR] Vivado not found ('${vivado_bin}'). Install Vivado or set" >&2
  echo "        VIVADO=/path/to/vivado. Vivado comes from the host's" >&2
  echo "        xilinx-fhs command, not from the Nix dev shell." >&2
  exit 127
fi

mkdir -p "${fpga_out_dir}"

echo "[INFO] Synthesizing sentinel_top for ${fpga_part} -> ${fpga_out_dir}"
exec "${vivado_bin}" -mode batch -notrace \
  -source "${project_root}/scripts/synth.tcl" \
  -tclargs -part "${fpga_part}" -top sentinel_top -out "${fpga_out_dir}"
