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

The Verilator datapath exposes a synchronous control bus for V2 development.
The bus is exercised by the RTL test harness; all registers reset to the values
shown below. The address bus is 6 bits wide to reach the V2 registers.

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

### V4 token-bucket rate limiting

`RATE_CTRL[0]` enables the limiter; it is clear after reset, so V0-V2 behaviour
is unchanged until software opts in. The bucket starts empty and holds at most
`RATE_BURST` tokens. Every 1024 clock cycles while enabled, `RATE_LIMIT` tokens
are added (saturating at the burst cap). A frame that passes the length,
EtherType, and V2 filter checks still needs one token: that token is consumed on
accept, regardless of frame length. With an empty bucket the frame is dropped and
counted in `DROPPED_COUNT`. Setting `RATE_LIMIT` to zero therefore blocks all
frames while enabled; clearing `RATE_CTRL[0]` bypasses the limiter entirely and
stops both token consumption and replenishment. Reducing `RATE_BURST` clamps the
current token count to the new cap. The filter check always runs before the rate
check, so a filtered frame never consumes a token. The full register contract is
in `hardware/fpga/rate_limiter_spec.md`.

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
`RATE_LIMIT`, `0x30` `RATE_BURST`) are implemented in `ethernet_echo.sv` and
forwarded by `sentinel_top.sv`; `cfg_addr` is 6 bits wide in both modules.
The limiter resets disabled, so V0-V2 behaviour is the default.

## Project status

V0 is complete. V1 added VLAN-aware parsing and a simulated control plane. V2
added a four-entry programmable exact-match filter on destination MAC addresses
with per-entry permit/deny actions and a configurable default action. V3 added
FPGA synthesis packaging. V4 adds a programmable token-bucket rate limiter with
a burst cap, disabled by default. Next steps are additional match fields and
board-specific FPGA validation.
