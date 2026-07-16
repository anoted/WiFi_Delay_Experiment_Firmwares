# 02-interferer

Adds RF interference into the mix: two standalone beacon-flood firmwares
transmit filler beacon frames on channel 1 to congest the air, while a
simplified Alice/Bob pair (fixed reply delay, channel 9) runs the
trigger/reply exchange to see how it holds up under interference. See
[00-base-reference](../00-base-reference/README.md) for the full protocol
description.

## Changes vs. 00-base-reference

### Alice - Trigger and Receive

- Same channel/interval change as in
  [01-delay-on-reply](../01-delay-on-reply/README.md): channel 9, fixed
  100 ms beacon interval (no sweep).

### Bob - Receive and Reply

- Channel 9.
- Reply delay is fixed again, but at **30 ms** (`RESP_DELAY_US = 30,000` µs)
  rather than base's 100 ms - no ramping like 01's Bob.

## New firmwares (not present in 00/01)

These are standalone and do **not** speak Alice/Bob's vendor-IE protocol -
they just flood the channel with generic beacon traffic.

### Interferer - Beacon Flood

- Continuously transmits generic 802.11 beacon frames (SSID
  `RF-INTERFERER`, spoofed source MAC) on channel 1 at a fixed ~1 ms
  interval to flood the channel with traffic.
- Logs a progress line every 500 frames sent.

### Interferer - Beacon Flood Random

- Same beacon flood, but the interval between frames is randomized every 10
  frames, uniformly between 1-10 ms (`esp_random()`), instead of a fixed
  1 ms - produces less predictable/bursty interference.
