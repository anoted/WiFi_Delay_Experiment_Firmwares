# 03-interferer-automated

Automates the delay sweep from
[01-delay-on-reply](../01-delay-on-reply/README.md) so it runs alongside the
interferer from [02-interferer](../02-interferer/README.md) without needing
to reflash Bob - Alice now tells Bob what delay to use, via the beacon
telemetry itself, and sweeps it for you. See
[00-base-reference](../00-base-reference/README.md) for the full protocol
description.

## Changes vs. 02-interferer

### Alice - Trigger and Receive

- Reverts to **channel 1** and to base's cycling beacon interval (25-150 ms,
  advancing every 200 beacons).
- Additionally tracks a `bob_delay_us` value - a new field added to the
  telemetry vendor IE payload - that increases by 12,500 µs every 3 full
  interval cycles, wrapping back to 0 past 100,000 µs (100 ms). This value is
  broadcast to Bob in every beacon so he knows what delay to reply with.

### Bob - Receive and Reply

- Reverts to **channel 1**.
- Instead of using a fixed/local `RESP_DELAY_US`, Bob now reads the
  `bob_delay_us` field out of Alice's telemetry and uses that as his reply
  delay (`g_current_bob_delay_us`) - the delay sweep is driven entirely by
  Alice and requires no changes to Bob's firmware between runs.

### Interferer - Beacon Flood / Interferer - Beacon Flood Random

- Beacon-flooding behavior is unchanged.
- Adds error-checking around `esp_wifi_80211_tx` (logs on failure) and
  guards against a zero-tick `vTaskDelay` when the configured interval
  rounds down to 0 ticks.
