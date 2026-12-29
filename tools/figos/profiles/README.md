# Device profiles

Each file describes one board: its panel, chip, sensors and what was checked on it. `bin/figos sim --profile ID` and
`bin/figos-board --board ID` read them, and `make test` checks the firmware's constants against them
(`tools/check-sensors.py`).

The supported profiles are `waveshare-amoled-1.75c`, `crowpanel-1.28` and [`m5stack-stopwatch`](../../../docs/stopwatch.md).
Both 16 MB boards require `--board ID` when flashing.

`m5stack-dial.json`, `waveshare-amoled-1.43.json` and `waveshare-amoled-2.06.json` are planning data for possible
boards. They are unsupported (`"supported": false`), and `bin/figos-board flash` refuses them (`--board` and
`FIGOS_BOARD` accept only supported boards). Each file's `status` says what is missing.
