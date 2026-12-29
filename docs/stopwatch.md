# M5Stack StopWatch (C152)

Use a separate build directory with ESP-IDF 5.5.2. The CrowPanel has the same 16 MB flash layout
but different pins. Check the physical model and [back up the factory firmware](getting-started.md#4-flash-a-board)
before flashing. The CLI and web installer refuse a conflicting model tag in an existing figOS
installation. Factory firmware and older builds have no tag. If an earlier install used the wrong
model, see [recovery](recovery.md#wrong-firmware-model).

```sh
idf.py -B build-m5stack-stopwatch -DFIGOS_BOARD=m5stack-stopwatch build
bin/figos-board --board m5stack-stopwatch flash
bin/figos sim --profile m5stack-stopwatch
```

Yellow A is the top button and blue B is the bottom button. Either button or a touch wakes the screen.
The separate [power key](recovery.md#hardware-recovery) controls reset and power-off. Settings › Vibration
controls notifications and alarms independently of speaker volume. The RX8130CE keeps UTC through power-off.

## Hardware checks

The [board profile](../tools/figos/profiles/m5stack-stopwatch.json) records measurements on a CST820B unit.
Use `board` on the USB console to check the keys, touch controller, TE period, power source and audio rails.
With `trace on`, check that touch coordinates cover the 466 × 466 panel without scaling. Finish with `trace off`.
The alternate CST9217 has only been tested with synthetic reports.

Use `tone` and `mic 1` for the ES8311, `imu` for the BMI270 and `vibrate 200` for the motor.
After a time sync and power cycle, check `rtc` against `time` before Wi-Fi reconnects.
Unplug USB for sleep tests. Check `power log` after waking on battery. Battery percentage is estimated
from voltage. Sleep time alone cannot establish current draw.

## Sources

The [C152 pin map and schematic](https://docs.m5stack.com/en/core/StopWatch) establish wiring and download
mode. The [M5Stack factory HAL](https://github.com/m5stack/M5StopWatch-UserDemo/tree/1eac41431de49ca72fc288d16c4fdd44adf67339/main/hal)
documents the panel sequence and both touch revisions. The [power demo](https://github.com/m5stack/M5StopWatch-PowerDemo/tree/a68d0302324f2b289a790d29fa8a3690abc21011/modules)
provides the I²S and rail reference. Register definitions come from the [M5PM1 manual](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/M5PM1_Datasheet_EN.pdf),
[M5IOE1 manual](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1210/IO_Expander_Datasheet_EN.pdf)
and [RX8130CE register manual](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1132/RX8130CE_cn-Register-Datasheet.pdf).
The [Bosch sensor API](https://github.com/boschsensortec/BMI270_SensorAPI/blob/41129fcfe39c583ee5462d79195741945d51c1fe/bmi270_maximum_fifo.c)
supplies the initialization bytes under its BSD 3-Clause license.
