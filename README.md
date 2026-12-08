# Sentinel

Sentinel is an FPGA Ethernet packet processor. The goal is to grow a small,
verified Layer 2 datapath into a programmable network pipeline for parsing,
match-action rules, filtering, and rate limiting.

V0 proves the full software-to-RTL path in simulation:

```text
C++ host <-> Linux TAP <-> Verilator <-> 8-bit AXI4-Stream RTL
```

## Key Goals

- Line-rate 1G/10G Ethernet packet processing on Xilinx Artix-7 (Nexys A7), verified from simulation to hardware.
- Programmable match-action pipeline with exact-match tables and per-rule actions, based on [P4](https://p4.org/).
- 802.1Q-aware parsing with runtime-configurable [EtherType](https://en.wikipedia.org/wiki/EtherType) filtering via a synchronous control bus.
- Token-bucket rate limiting with burst control, enforced deterministically in RTL.
- Fully open simulation loop: C++ host <-> Linux TAP <-> [Verilator](https://www.veripool.org/verilator/) <-> 8-bit [AXI4-Stream](https://developer.arm.com/documentation/ihi0051/latest/) RTL.
- Synthesizable SystemVerilog with a one-command Vivado flow (`fpga-synth`) and timing-closed 100 MHz+ operation.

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

The Verilator datapath exposes a synchronous control bus for development.
The bus is exercised by the RTL test harness; all registers reset to the values
shown below. The address bus is 6 bits wide to reach the extended registers.

| Address | Register | Access | Reset value |
| --- | --- | --- | --- |
| `0x00` | `CONTROL` (bit 0: enable) | read/write | `1` |
| `0x04` | `ALLOWED_ETHERTYPE` | read/write | `0x88B5` |
| `0x08` | `VLAN_ETHERTYPE` | read/write | `0x8100` |
| `0x0C` | `ACCEPTED_COUNT` | read-only | `0` |
| `0x10` | `DROPPED_COUNT` | read-only | `0` |
| `0x14` | `RULE_SEL` (entry 0-3) | read/write | `0` |
| `0x18` | `RULE_MAC_HI` (destination MAC bits 47:16) | read/write | `0` |
| `0x1C` | `RULE_MAC_LO` (destination MAC bits 15:0) | read/write | `0` |
| `0x20` | `RULE_CFG` (bit 0: valid, bit 1: permit) | read/write | `0` |
| `0x24` | `FILTER_CTRL` (bit 0: filter_enable, bit 1: default_permit) | read/write | `3` |
| `0x28` | `RATE_CTRL` (bit 0: rate_enable) | read/write | `0` |
| `0x2C` | `RATE_LIMIT` (tokens added per 1024 clocks) | read/write | `16` |
| `0x30` | `RATE_BURST` (bucket capacity) | read/write | `64` |

`RULE_SEL` selects which of the four exact-match entries is accessed by
`RULE_MAC_HI`, `RULE_MAC_LO`, and `RULE_CFG`; reads return the programmed values
for the selected entry. All entries reset invalid. When `filter_enable` is
clear, filtering is bypassed and frames are accepted as before. Otherwise, a
frame whose destination MAC matches a valid entry is echoed when that entry's
permit bit is set, and dropped (counted in `DROPPED_COUNT`) when it is clear.
Frames with no valid match follow `default_permit`.

Configuration writes are applied on the following clock edge. Counters count
completed frames, not individual stream beats.

### Token-bucket rate limiting

Set `RATE_CTRL[0]` to enable the limiter (disabled by default). While enabled,
up to `RATE_LIMIT` tokens are added every 1024 clocks, capped at `RATE_BURST`.
Each accepted frame consumes one token; frames arriving with an empty bucket
are dropped and counted in `DROPPED_COUNT`. Filtering runs first, so filtered
frames never consume tokens. See `hardware/fpga/rate_limiter_spec.md` for the
full register contract.

## End-to-end demo

On Linux with `/dev/net/tun` and unprivileged user/network namespaces enabled:

```bash
./scripts/run_tap_demo.sh
```

The demo sends `Hello` through AF_PACKET, the TAP bridge, and the Verilated RTL,
then verifies the returned frame. It runs in an isolated namespace and does not
create a persistent interface or change the host firewall.

## FPGA synthesis

The packaging adds an FPGA-facing wrapper around the verified datapath:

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
`RATE_LIMIT`, `0x30` `RATE_BURST`) are implemented in `ethernet_echo.sv` and
forwarded by `sentinel_top.sv`; `cfg_addr` is 6 bits wide in both modules.
The limiter resets disabled, so default forwarding is unaffected.
