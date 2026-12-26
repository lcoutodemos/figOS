# Device profiles

Each file describes one board: its panel, chip, sensors and what was checked on it. `bin/figos sim --profile ID` and
`bin/figos-board --board ID` read them, and `make test` checks the firmware's constants against them
(`tools/check-sensors.py`).

Firmware targets (`"supported": true`): `waveshare-amoled-1.75c.json`, `crowpanel-1.28.json` and
`t-encoder-pro.json`. The T-Encoder target is experimental and not hardware-verified; see
[its bring-up notes](../../../docs/t-encoder-pro.md). Its 390 px simulator has touch and a crown but no LEDs,
bottom button, audio codec or IMU. `"supported"` means selectable, not that every peripheral has been verified.

CrowPanel and T-Encoder both have 16 MB flash: flashing requires an explicit `--board` for either one.

`m5stack-dial.json`, `waveshare-amoled-1.43.json` and `waveshare-amoled-2.06.json` are planning data for possible
boards. They are unsupported (`"supported": false`), and `bin/figos-board flash` refuses them (`--board` and
`FIGOS_BOARD` accept only supported boards). Each file's `status` says what is missing.
