# Sentinel

Sentinel is a programmable FPGA Ethernet packet processor developed with
C++, SystemVerilog, and Verilator. The V0 MVP uses handwritten RTL to implement
a complete simulated Layer 2 datapath: it accepts an Ethernet frame over an
8-bit AXI4-Stream interface, validates it, swaps its source and destination MAC
addresses, and returns the payload unchanged. HLS exploration remains future
work rather than a claim of the current implementation.

## MVP behavior

- Accepts untagged Ethernet frames from 60 through 1514 bytes.
- Accepts the experimental EtherType `0x88B5` only.
- Buffers one frame at a time and applies backpressure while transmitting.
- Swaps the six-byte source and destination MAC addresses.
- Preserves the EtherType, payload, and padding.
- Drops runt, oversized, and unsupported frames without emitting partial data.
- Holds output data stable while the downstream AXI4-Stream endpoint stalls.

The automated RTL suite covers the minimum and maximum legal lengths, invalid
EtherTypes, runt frames, oversized frames, payload preservation, and output
backpressure.

## Architecture

```mermaid
flowchart LR
    H[C++ host] <-->|AF_PACKET| T[Linux TAP]
    T <-->|raw Ethernet frames| S[Verilator harness]
    S <-->|8-bit AXI4-Stream| F[Sentinel RTL]
    F --> V[validate frame]
    V --> M[swap MAC addresses]
    M --> S
```

The TAP harness is simulation infrastructure and is not part of the
synthesized datapath.

## Build and test

```bash
nix develop
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

Run the rootless end-to-end TAP demonstration on a Linux host that enables
unprivileged user/network namespaces and exposes `/dev/net/tun`:

```bash
./scripts/run_tap_demo.sh
```

Expected host output:

```text
[TX] Sending 60-byte Ethernet frame on sentinel0
[RX] Echo response received
[RX] Payload: Hello
[PASS] Ethernet echo verified
```

The demo creates an isolated user and network namespace. It does not create a
persistent TAP device, change the host firewall, or require a passwordless
`sudo` rule.

## Repository layout

```text
hardware/       Synthesizable AXI4-Stream Ethernet datapath
include/        Shared Ethernet frame helpers
simulation/     Verilator-to-TAP bridge
software/       AF_PACKET host application
tests/          Cycle-accurate RTL tests
scripts/        Build and rootless demonstration helpers
```

## Roadmap

- **V0:** simulated Ethernet communication and MAC swap (implemented)
- **V1:** Ethernet, IPv4, TCP, and UDP parsing
- **V2:** programmable match-action engine
- **V3:** software control plane
- **V4:** firewall, flow tracking, and rate limiting
- **V5:** pipeline optimization and HLS/RTL comparison
- **V6:** physical FPGA deployment

The experimental EtherType is intended only for an isolated virtual network.
