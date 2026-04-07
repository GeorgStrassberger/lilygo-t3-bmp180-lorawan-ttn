# LoRaWAN Node

This project is intended as a simple, hands-on introduction to the complete LoRaWAN data flow: a custom sensor node measures values, sends them to TTN via LoRaWAN, and makes the data centrally available there.

The goal is to build and understand the full end-to-end workflow once, so the data can later be used in downstream systems, for example for database storage, dashboard/chart visualization, or integration into smart home software.

---

ESP32 LoRaWAN node with a BMP180 sensor:
- reads `temperature`, `pressure`, `altitude`
- shows values on onboard OLED
- sends uplinks to TTN (OTAA)
- supports downlink to change uplink interval at runtime

## Hardware
- Board: `LILYGO T3 V1.6.1` (SX1276/SX1278 variant)
- Sensor: `BMP180` (I2C)
- Network: `The Things Stack / TTN`

> Note: Depending on your location, you may also need your own LoRaWAN gateway if no public/nearby TTN gateway is reachable.

![PINOUT](./assets/LILYGO_T3_V161_PIN.jpg)
![CABLE](./assets/lilygo-t3-v161_bmp180_fritzing.jpg)

## Project structure
- [`src/README.md`](./src/README.md): firmware source (`main.cpp`)
- [`include/README.md`](./include/README.md): headers and OTAA key template
- [`project_config/README.md`](./project_config/README.md): LMIC region/radio config
- [`ttn-payload-formatters/README.md`](./ttn-payload-formatters/README.md): TTN uplink/downlink formatter scripts
- [`assets/README.md`](./assets/README.md): documentation images
- [`lib/README.md`](./lib/README.md): optional private libraries
- [`test/README.md`](./test/README.md): PlatformIO unit test folder

## TTN setup (EU868)
Open TTN Console: <https://eu1.cloud.thethings.network/console>

Create an end device manually:
1. `Frequency plan`: `Europe 863-870 MHz (SF9 for RX2 - recommended)`
2. `LoRaWAN version`: `LoRaWAN Specification 1.0.2`
3. `Regional Parameters version`: `RP001 Regional Parameters 1.0.2 revision B`
4. Copy `JoinEUI`, `DevEUI`, `AppKey` into `include/secrets.h`

Example `include/secrets.h`:

```cpp
#pragma once
#include <Arduino.h>
#include <lmic/oslmic_types.h>

// OTAA credentials (MSB format)
static const u1_t PROGMEM JOIN_EUI[8] = {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00};
static const u1_t PROGMEM DEV_EUI[8]  = {0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88};
static const u1_t PROGMEM APP_KEY[16] = {
  0xAB,0x12,0xCD,0x34,0xEF,0x56,0xAB,0x78,
  0xCD,0x90,0xEF,0x00,0xAA,0xBB,0x11,0x12
};
```

## Build and flash
```bash
platformio run
platformio run --target upload
platformio device monitor
```

Expected serial flow:
- `EV_JOINING`
- `EV_JOINED`
- `EV_TXCOMPLETE`

## Uplink payload format (Port 1)
6-byte binary payload:
- Byte `0..1`: `int16` temperature in `degC * 100`
- Byte `2..3`: `uint16` pressure in `hPa * 10`
- Byte `4..5`: `int16` altitude in `m * 10`

### TTN uplink decoder
```js
function decodeUplink(input) {
  const b = input.bytes;
  if (b.length < 6) return { errors: ["payload too short"] };

  let t = (b[0] << 8) | b[1];
  let p = (b[2] << 8) | b[3];
  let a = (b[4] << 8) | b[5];

  if (t & 0x8000) t -= 0x10000;
  if (a & 0x8000) a -= 0x10000;

  return {
    data: {
      temperature_c: t / 100,
      pressure_hpa: p / 10,
      altitude_m: a / 10
    }
  };
}
```

## Downlink: change send interval
Supported command on Port `1`:
- `0x01 <hi> <lo>` -> set interval in seconds (`30..3600`)

Current firmware behavior:
- default after reboot: `300s`
- downlink can change interval at runtime

### TTN downlink encoder
```js
function encodeDownlink(input) {
  const seconds = Number(input.data.set_interval_s);

  if (!Number.isInteger(seconds)) {
    return { errors: ["set_interval_s must be an integer"] };
  }
  if (seconds < 30 || seconds > 3600) {
    return { errors: ["set_interval_s must be between 30 and 3600"] };
  }

  return {
    fPort: 1,
    bytes: [0x01, (seconds >> 8) & 0xff, seconds & 0xff]
  };
}
```

Example JSON in TTN:

```json
{ "set_interval_s": 120 }
```

## Important
`include/secrets.h` contains sensitive OTAA keys.

- Do not publish real keys.
- Replace with placeholders before pushing.
- If keys were already exposed, rotate them in TTN immediately.
