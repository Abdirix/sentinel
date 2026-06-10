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

## End-to-end demo

On Linux with `/dev/net/tun` and unprivileged user/network namespaces enabled:

```bash
./scripts/run_tap_demo.sh
```

The demo sends `Hello` through AF_PACKET, the TAP bridge, and the Verilated RTL,
then verifies the returned frame. It runs in an isolated namespace and does not
create a persistent interface or change the host firewall.

## Project status

V0 is complete. V1 begins with VLAN-aware protocol parsing; next steps are a
programmable match-action stage, a software control plane, and finally FPGA
synthesis.
