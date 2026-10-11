# Sentinel

Sentinel is an FPGA Ethernet packet processor. The goal is to grow a small,
verified Layer 2 datapath into a programmable network pipeline for parsing,
match-action rules, filtering, and rate limiting.

V0 proves the full software-to-RTL path in simulation:

```text
C++ host <-> Linux TAP <-> Verilator <-> 8-bit AXI4-Stream RTL
```

## What the MVP does

- Accepts 60-1514 byte Ethernet frames with EtherType `0x88B5`, including
  single 802.1Q VLAN tags
- Swaps source and destination MAC addresses
- Preserves the payload and padding
- Drops runt, oversized, and unsupported frames
- Handles AXI4-Stream backpressure without changing stalled output

The V0 datapath is handwritten SystemVerilog. HLS and physical FPGA deployment
are later milestones, not features of this release.

## Build and test

```bash
nix develop
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

The V0 host tool can also be built as a Nix package:

```bash
nix build path:.
./result/bin/sentinel-host --interface sentinel0
```

The tests cover valid minimum/maximum frames, malformed frames, MAC swapping,
payload preservation, `TLAST`, recovery after drops, and backpressure.

### Simulated control plane

The Verilator datapath exposes a synchronous control bus for V1 development.
The bus is exercised by the RTL test harness; all registers reset to the values
shown below.

| Address | Register | Access | Reset value |
| --- | --- | --- | --- |
| `0x00` | `CONTROL` (bit 0: enable) | read/write | `1` |
| `0x04` | `ALLOWED_ETHERTYPE` | read/write | `0x88B5` |
| `0x08` | `VLAN_ETHERTYPE` | read/write | `0x8100` |
| `0x0C` | `ACCEPTED_COUNT` | read-only | `0` |
| `0x10` | `DROPPED_COUNT` | read-only | `0` |

Configuration writes are applied on the following clock edge. Counters count
completed frames, not individual stream beats.

## End-to-end demo

On Linux with `/dev/net/tun` and unprivileged user/network namespaces enabled:

```bash
./scripts/run_tap_demo.sh
```

The demo sends `Hello` through AF_PACKET, the TAP bridge, and the Verilated RTL,
then verifies the returned frame. It runs in an isolated namespace and does not
create a persistent interface or change the host firewall.

## FPGA synthesis (V3)

The V3 packaging adds an FPGA-facing wrapper around the verified datapath:

- `hardware/fpga/sentinel_top.sv` — `clk`, active-high `rst`, AXI4-Stream
  slave/master ports, and the control-register bus forwarded to `ethernet_echo`
- `hardware/fpga/constraints.xdc` — 100 MHz clock (10 ns period), synchronous
  reset, and input/output delays
- `scripts/synth.tcl` — Vivado non-project batch flow (`read_verilog`,
  `synth_design`, `write_checkpoint`) with timing and utilization reports
- `scripts/build_fpga.sh` — shell entry point for the same flow

From the Nix dev shell:

```bash
nix develop
cmake -S . -B build -G Ninja
cmake --build build --target fpga-synth
```

`fpga-synth` is an explicit target and is not part of the default build. It
requires Vivado, which is provided by the host's `xilinx-fhs` command rather
than by the Nix shell. Set `FPGA_PART` (default `xc7a100tcsg324-1`) at CMake
configure time, or use the environment variables `FPGA_PART`, `FPGA_OUT_DIR`,
and `VIVADO` when calling the script directly:

```bash
./scripts/build_fpga.sh
```

Vivado can also be invoked directly, bypassing CMake and the shell wrapper:

```bash
vivado -mode batch -source scripts/synth.tcl \
  -tclargs -part xc7a100tcsg324-1 -top sentinel_top -out build/fpga
```

Run `./scripts/build_fpga.sh --help` to list the environment variables accepted
by the wrapper. The checkpoint and reports are written to `build/fpga/`. Board-specific pin
locations are intentionally left out of `constraints.xdc`.

The token-bucket rate-limiter registers (`0x28` `RATE_CTRL`, `0x2C`
`RATE_LIMIT`, `0x30` `RATE_BURST`) are specified in
`hardware/fpga/rate_limiter_spec.md` but are **not implemented** in RTL yet.
The limiter resets disabled, so current behaviour is unchanged.

## Project status

V0 is complete. V1 now includes VLAN-aware parsing and a simulated control
plane; next steps are programmable match-action rules and FPGA synthesis.
