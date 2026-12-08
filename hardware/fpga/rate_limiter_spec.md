# V4 token-bucket rate limiter — register interface

**Status: implemented.** The limiter is in `hardware/ethernet_echo.sv` and its
control bus is forwarded by `hardware/fpga/sentinel_top.sv`. The V0-V2 datapath
and filter semantics are unchanged.

## Goal

An optional token-bucket limiter in front of the existing accept/drop decision
in `ethernet_echo`. Each accepted frame consumes one token. Tokens are
replenished at a programmable rate and capped at a programmable burst size. The
limiter is **disabled after reset** so existing V0-V2 behaviour is preserved
until software explicitly enables it.

## New registers

| Address | Name | Access | Reset value | Description |
| --- | --- | --- | --- | --- |
| `0x28` | `RATE_CTRL` | read/write | `0x00000000` | bit 0: `RATE_ENABLE` (1 = limiting active). Bits 31:1 reserved, read as 0. |
| `0x2C` | `RATE_LIMIT` | read/write | `0x00000010` | Tokens added every 1024 `clk` cycles while enabled. `0` adds no tokens. |
| `0x30` | `RATE_BURST` | read/write | `0x00000040` | Bucket capacity / maximum accumulated tokens. `0` permits no burst. |

Reset disabled (bit 0 of `RATE_CTRL` clear) is the compatibility guarantee: with
the limiter bypassed, `RATE_LIMIT` and `RATE_BURST` are ignored and frames are
accepted or dropped exactly as in V2. The non-zero register defaults (16 tokens
per refill, burst 64) give a sane rate if software only sets the enable bit;
they take no effect while disabled.

## Operation

1. Maintain a token counter, saturating at `RATE_BURST`. The bucket is **empty**
   after reset (`0` tokens), so enabling the limiter does not grant a free burst.
2. Every 1024 rising edges of `clk` *while enabled*, add `RATE_LIMIT` tokens,
   saturating at `RATE_BURST`. The 1024-cycle counter is frozen while disabled.
3. A frame that passes the length, EtherType/VLAN, control-enable, and V2 filter
   checks also needs one token when `RATE_CTRL[0]` is 1. With a token available,
   consume it and accept the frame; otherwise drop the frame and increment the
   existing `DROPPED_COUNT` (`0x10`). One token is charged per **frame**, not per
   byte or stream beat.
4. When `RATE_CTRL[0]` is 0, no tokens are consumed or replenished and the
   existing accept path is unchanged.
5. `ACCEPTED_COUNT` (`0x0C`) and `DROPPED_COUNT` (`0x10`) keep counting complete
   frames, including drops caused by rate limiting.
6. Writing a `RATE_BURST` below the current token count clamps the bucket
   immediately, preserving the invariant `tokens <= RATE_BURST`.
7. The V2 filter check precedes the rate check: a frame rejected by the filter
   is dropped without consuming a token.

Register writes take effect on the following clock edge and reads are
registered with one cycle of latency, matching the existing control bus.

## Control bus

`cfg_addr` is 6 bits wide in both `ethernet_echo` and `sentinel_top`, covering
`0x00`-`0x3C`. All V0-V2 register addresses are numerically unchanged. The
C++ RTL test harness uses the same 6-bit bus.

## Verification

The Verilator RTL tests in `tests/rtl_test.cpp` cover:

- Reset defaults: `RATE_CTRL[0] = 0`, `RATE_LIMIT = 16`, `RATE_BURST = 64`, and
  an unlimited accept path while disabled.
- `RATE_BURST = 3` accepts exactly three frames after one refill and drops the
  fourth; `ACCEPTED_COUNT`/`DROPPED_COUNT` track the result.
- `RATE_LIMIT = 1` adds exactly one token per 1024 cycles; a frame is accepted
  again only after the next refill interval.
- Reprogramming `RATE_LIMIT`/`RATE_BURST` with readback, zero limit blocking,
  burst clamping, and clearing the enable bit restoring V0 behaviour.
- Filter-before-rate ordering: a filter-denied frame does not spend a token.

Run `nix develop . --command bash -c 'cmake -S . -B build -G Ninja && cmake
--build build && ctest --test-dir build --output-on-failure'`; Verilator lint is
also clean for both `ethernet_echo` and `sentinel_top`.
