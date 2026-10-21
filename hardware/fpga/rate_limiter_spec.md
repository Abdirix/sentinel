# V3 token-bucket rate limiter — register interface (draft)

**Status: interface specification only.** No rate-limiter RTL is implemented by
this change. `ethernet_echo.sv` and `sentinel_top.sv` keep their current
behaviour; this document fixes the register contract so a follow-up can add the
datapath without changing the control-plane API.

## Goal

Add an optional token-bucket limiter in front of the existing accept/drop
decision in `ethernet_echo`. Each accepted frame consumes one token. Tokens are
replenished at a fixed, programmable rate and capped at a programmable burst
size. The limiter is **disabled after reset** so existing V0/V1 behaviour is
preserved until software explicitly enables it.

## New registers

| Address | Name | Access | Reset value | Description |
| --- | --- | --- | --- | --- |
| `0x28` | `RATE_CTRL` | read/write | `0x00000000` | bit 0: `RATE_ENABLE` (1 = limiting active). Bits 31:1 reserved, write as 0. |
| `0x2C` | `RATE_LIMIT` | read/write | `0x00000000` | Tokens replenished every 1024 `clk` cycles. `0` adds no tokens. |
| `0x30` | `RATE_BURST` | read/write | `0x00000000` | Bucket capacity / maximum accumulated tokens. `0` permits no burst. |

Reset disabled (bit 0 of `RATE_CTRL` clear) is the key compatibility guarantee:
with the limiter bypassed, `RATE_LIMIT` and `RATE_BURST` are ignored and frames
are accepted or dropped exactly as today.

## Operation

1. Maintain a token counter, saturating at `RATE_BURST`.
2. Every 1024 rising edges of `clk`, add `RATE_LIMIT` tokens, saturating at
   `RATE_BURST`.
3. When `RATE_CTRL[0]` is 1, a frame that passes the existing length and
   EtherType/VLAN checks also needs one token. With a token available, consume
   it and accept the frame; otherwise drop the frame and increment the existing
   `DROPPED_COUNT` (`0x10`).
4. When `RATE_CTRL[0]` is 0, skip steps 2–3: no tokens are consumed or
   replenished and the existing accept path is unchanged.
5. `ACCEPTED_COUNT` (`0x0C`) and `DROPPED_COUNT` (`0x10`) keep counting complete
   frames, including drops caused by rate limiting.

Register writes take effect on the following clock edge and reads are
registered with one cycle of latency, matching the existing control bus.

## Control-bus implications (for the follow-up)

The current `cfg_addr` bus is 5 bits wide, covering addresses `0x00`–`0x1C`.
Addresses `0x28`, `0x2C`, and `0x30` need a 6-bit address (range `0x00`–`0x3C`).
Widen `cfg_addr` to 6 bits in both `ethernet_echo` and `sentinel_top`, update the
`case` decode to the full-width literals, and keep all existing register
addresses numerically unchanged. The C++ simulation harness and host tool must
be updated in the same follow-up; nothing in this change depends on the wider
bus.

## Verification plan for the follow-up

- After reset, `RATE_CTRL[0]` reads 0 and limiting is inactive.
- With `RATE_CTRL[0] = 1`, `RATE_LIMIT = 0` and `RATE_BURST = 0`, frames are
  dropped; clearing the enable bit restores acceptance.
- `RATE_BURST = N` permits exactly `N` back-to-back frames before drops, and
  tokens refill at the configured `RATE_LIMIT`/1024-cycle rate without
  exceeding the burst cap.
- Existing V0/V1 RTL tests continue to pass unchanged while the limiter is
  disabled.
