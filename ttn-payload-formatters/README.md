# TTN payload formatters

Use these scripts in TTN to decode uplinks and encode downlinks.

## Files in this folder
- `uplink.js`: `decodeUplink(input)` for sensor values
- `downlink.js`: `encodeDownlink(input)` for interval command (`set_interval_s`)

## TTN setup
In your end device:
1. Open `Payload formatters`.
2. Add JavaScript formatter for `Uplink`.
3. Add JavaScript formatter for `Downlink`.
4. Paste the scripts from this folder.

## Screenshots
![Uplink](../assets/uplink.png)
![Downlink](../assets/downlink.png)

See also: [`../README.md`](../README.md)

## Live data

![Live data](../assets/live-data.png)
