# 01-delay-on-reply

Same trigger/responder pair as [00-base-reference](../00-base-reference/README.md),
moved to a quieter channel and with an auto-ramping reply delay instead of a
fixed one, to observe how increasing response latency affects trigger-to-reply
timing.

## Changes vs. 00-base-reference

### Alice - Trigger and Receive

- Beacon interval no longer cycles - fixed at 100 ms (`BEACON_INTERVAL_MS`)
  instead of base's 25-150 ms sweep.
- Print message field labels renamed (`interval`/`trigger` instead of
  `trigger_interval`/`trigger_to_reply`) - cosmetic only, same measurements.

### Bob - Receive and Reply - Delayed (renamed from "Bob - Receive and Reply")

- Reply delay is no longer fixed. It starts at 0 ms and automatically
  increases by 30 ms every 30 seconds, wrapping back to 0 once it exceeds
  200 ms - sweeps response latency over the course of a single run instead of
  requiring a reflash per delay value.
- `TAG` changed to `"ResponderDelayed"`.
- Responder task priority raised (2 to 5).
- Timing-diagnostics task is always enabled (was optional/disabled in base).
