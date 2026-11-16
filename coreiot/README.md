# CoreIOT setup (M4)

## Devices to create
| Device | Used by | Data |
|---|---|---|
| `hub-node` | hub firmware (MQTT, token auth) | fall, fallScore, accMagG, heartRate |
| `room-sensor` | Tasmota node (T01) | temperature, humidity (see tasmota_setup.md) |

## Telemetry keys (agree on these - everyone depends on them)
`fall` (bool), `fallScore` (0-1), `accMagG`, `heartRate` (bpm), `device` (wearable id)

## TODO list
- [ ] T11: dashboard from a template: fall status card, heart-rate chart, fall history table, RPC button (e.g. "silence alarm")
- [ ] T12: RuleChain: `Message Type Switch -> Script filter (fall == true) -> Create Alarm -> Notification`
      Also: Heart rate > 120 or < 40 => alarm.  Bonus: no telemetry for 30 s => "device offline".
- [ ] T13: alert notification (email / Telegram / push) when an alarm is created
- [ ] Export the RuleChain JSON and dashboard JSON into this folder (they count as evidence + backup!)
- [ ] (stretch) T14 OTA firmware update, N05 custom mobile app
