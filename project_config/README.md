# project_config/

Project-local configuration for the LMIC library.

## File
- `lmic_project_config.h`
  - region: `CFG_eu868`
  - radio: `CFG_sx1276_radio`

This file is injected via `platformio.ini`:
- `-D ARDUINO_LMIC_PROJECT_CONFIG_H=lmic_project_config.h`
- `-I project_config`

See also: [`../README.md`](../README.md)
