# 00-base-reference

Baseline reference experiment establishing the trigger/responder beacon
exchange used by every other set in this repo. No RF interference and no
delay sweep - Bob's reply delay is a fixed constant. Use this set to validate
the hardware/RF link and establish baseline timing before running the other
experiments.

## Shared protocol

Both firmwares communicate using raw, unassociated 802.11 **beacon frames**
(`esp_wifi_80211_tx` in promiscuous mode), broadcast on **Wi-Fi channel 1**.
Each frame carries a custom vendor-specific information element:

- OUI: `AA:BB:CC`
- Payload (`telemetry_t`): `device_id`, `last_rssi`, `seq` (a 12-bit beacon
  sequence number is also carried in the standard 802.11 sequence-control
  field).

Each device promiscuously sniffs management frames, ignores its own beacons
(matched by source MAC), and scans incoming frames for the `0xDD` vendor IE
with the matching OUI to identify a peer's beacon.

## Alice - Trigger and Receive

Role: **initiator/trigger** (`DEVICE_ID = 0x01`, `TAG = "Trigger"`).

- Continuously transmits beacon frames on channel 1. The interval starts at
  25 ms and increases by 25 ms every 200 beacons sent, wrapping back to 25 ms
  once it exceeds 150 ms - so it repeatedly sweeps 25 → 50 → 75 → 100 → 125 →
  150 ms.
- Listens for Bob's reply beacon (matched via the vendor IE) and, on
  reception, prints timing/RSSI stats through a dedicated print task: local
  RSSI, Bob's reported RSSI, ISR callback duration, RX interval between
  replies, and trigger-to-reply latency.
- Runs as two FreeRTOS tasks: a high-priority `trigger_task` (beacon TX) and
  a `print_task` (stats output) that can preempt it.

## Bob - Receive and Reply

Role: **responder** (`DEVICE_ID = 0x02`, `TAG = "Responder"`).

- Listens for Alice's trigger beacon. On match, an ISR captures her sequence
  number and RSSI, stores them in a queue, and notifies a responder task.
- The responder task drains the queue (keeping only the latest event), then
  busy-waits for a **fixed** `RESP_DELAY_US` (100,000 µs = 100 ms) measured
  from the moment the trigger was received, before building and transmitting
  its own reply beacon carrying its measured RSSI.
- An optional timing-diagnostics task (`timing_task`) can log
  callback/handover/drain/interval durations, but it is **disabled by
  default** (`timing_queue_enabled = false`).
- Channel 1, same vendor-IE protocol as Alice.
