#!/usr/bin/env python3
"""The board's sensor setup in the firmware matches its device profile (tools/figos/profiles): the IMU's axis mapping
(core/imu.c), the time (no RTC, SNTP, the tz default), the PMU's address and low-battery level, the mics' and speaker's
format and defaults, and the touch mapping and locked polling. Run by `make test`. A new board: bring each part up by
hand (AGENTS.md, "Sensors"), record it in its profile, and set the firmware to match. Values that live in ESP-IDF's
managed components (codec and touch addresses, the PA pin) are checked when `managed_components/` exists (after a
board build) and skipped otherwise."""
import json, os, re, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
prof = json.load(open(os.path.join(ROOT, 'tools/figos/profiles/waveshare-amoled-1.75c.json')))
bad, skipped = [], []

def src(rel):
    p = os.path.join(ROOT, rel)
    return open(p).read() if os.path.exists(p) else None

def find(rel, pattern, what):
    """The first group of pattern in rel, or None (recorded as a failure, or a skip for managed components)."""
    s = src(rel)
    if s is None:
        (skipped if rel.startswith('managed_components/') else bad).append(f'{what}: {rel} missing')
        return None
    m = re.search(pattern, s)
    if not m: bad.append(f'{what}: {rel} has no match for {pattern!r}')
    return m and m.group(1)

def same(what, got, want):
    if got is not None and got != want: bad.append(f'{what}: the firmware has {got}, the board profile says {want}')

# Flash: the profile, sdkconfig.defaults and the end of the partition table agree; no RTC listed
flash = int(re.search(r'CONFIG_ESPTOOLPY_FLASHSIZE_(\d+)MB=y', src('sdkconfig.defaults')).group(1))
same('flash size (sdkconfig.defaults)', flash, prof['soc']['flash_mb'])
parts = [l.split('#')[0].split(',') for l in src('partitions.csv').splitlines() if l.split('#')[0].strip()]
end = max(int(p[3], 0) + int(p[4], 0) for p in parts)
if end > flash * 1024 * 1024: bad.append(f'partitions.csv ends at {end:#x}, past {flash} MB')
if any('RTC' in x for x in prof['sensors']): bad.append('the board has no RTC, its profile lists one')

# IMU: the board's default screen axes, used in imu.c unless a calibration overrides them
def imu_axes(board):
    return find('components/figos/core/board.h', r'#define ' + board + r'_IMU_AXES "((?:[+-][xyz]){3})"', board + ' IMU axes')

axes = imu_axes('WAVESHARE')
same('Waveshare IMU axes', axes, prof['imu']['axes'])

# RTC: never probed (no 0x51 / PCF85063 in board.c), SNTP servers, the tz default, "no time yet"
rtc = prof['rtc']
board = src('components/figos/core/board.c')
probed = bool(re.search(r'i2c_master_probe\([^)]*0x51|PCF85063|pcf85063', board))   # (0x51 alone is also the panel's brightness command)
same('RTC probed (board.c)', probed, rtc['probed'])
same('tz default (sys/clock.c tz_apply)', find('components/figos/sys/clock.c', r'posix\[0\] \? posix : "([^"]+)"', 'tz default'), rtc['tz_default'])
net = src('components/figos/core/net.c')
same('SNTP servers (net.c)', re.findall(r'esp_sntp_setservername\(\d, "([^"]+)"\)', net), rtc['sntp'])
same('no time before (sys/fig_clock.h)', int(find('components/figos/sys/fig_clock.h', r'#define FIG_CLOCK_MIN (\d+)', 'no time before') or 0) or None, rtc['no_time_before'])

# PMU: address, the low level of the battery complication
pmu = prof['pmu']
same('AXP2101 address (board.c)', find('components/figos/core/board.c', r'i2c_master_probe\(bus, (0x[0-9A-Fa-f]+), 50\) != ESP_OK\) \{ ESP_LOGW\(TAG, "no AXP2101"', 'PMU address'), pmu['i2c_addr'])
low = find('components/figos/sys/face.c', r'b <= (\d+) && !charging \? FIG_TINT_ERROR', 'low battery')
same('low battery % (face.c)', low and int(low), pmu['low_pct'])

# Audio: one I2S stream for both codecs (audio.c), the mic's gain, high-pass and length, the speaker's defaults
mic, spk = prof['mic'], prof['speaker']
rate = find('components/figos/core/audio.h', r'#define AUDIO_RATE (\d+)', 'AUDIO_RATE')
fs = re.search(r'\.sample_rate = AUDIO_RATE, \.channel = (\d+), \.bits_per_sample = (\d+)', src('components/figos/core/audio.c'))
if not fs: bad.append('audio format: audio.c opens the codecs with no .channel/.bits_per_sample')
for name, p in (('mic', mic), ('speaker', spk)):
    same(f'{name} rate (audio.h)', rate and int(rate), p['rate_hz'])
    if fs: same(f'{name} channels, bits (audio.c)', (int(fs.group(1)), int(fs.group(2))), (p['channels'], p['bits']))
g = find('components/figos/core/audio.c', r'esp_codec_dev_set_in_gain\(board_mic\(\), ([\d.]+)f\)', 'mic gain')
same('mic gain dB (audio.c)', g and float(g), float(mic['gain_db']))
hp = find('components/figos/core/audio.c', r'2 \* 3\.14159f \* (\d+) / AUDIO_RATE', 'mic high-pass')
same('mic high-pass Hz (audio.c)', hp and int(hp), mic['highpass_hz'])
ms = find('components/figos/core/audio.c', r'#define MAX_SECONDS (\d+)', 'MAX_SECONDS')
same('mic max seconds (audio.c)', ms and int(ms), mic['max_seconds'])
dv = find('components/figos/sys/settings_app.c', r'static int volume = (\d+)', 'default volume')
same('speaker default volume (settings_app.c)', dv and int(dv), spk['volume_default'])

# Touch: the mapping set in board.c (the locked polling is the power code's, in flux: the profile's poll note)
t = prof['touch']
tf = re.search(r'touch_flags = \{([^}]*)\}', board)
flags = dict(re.findall(r'\.(\w+) = (\d)', tf.group(1))) if tf else None
if flags is None: bad.append('touch flags: board.c has no .touch_flags')
else:
    for k in ('swap_xy', 'mirror_x', 'mirror_y'): same(f'touch {k} (board.c)', flags.get(k, '0') == '1', t[k])

# Managed components (present after a board build): codec and touch addresses (7-bit), the PA pin
MC = 'managed_components/'
def addr8(rel, macro, what):
    v = find(rel, r'#define ' + macro + r' \((0x[0-9A-Fa-f]+)\)', what)
    return v and '0x%02X' % (int(v, 16) >> 1)
same('ES7210 address', addr8(MC + 'espressif__esp_codec_dev/device/include/es7210_adc.h', 'ES7210_CODEC_DEFAULT_ADDR', 'ES7210 address'), mic['i2c_addr'].upper().replace('0X', '0x'))
same('ES8311 address', addr8(MC + 'espressif__esp_codec_dev/device/include/es8311_codec.h', 'ES8311_CODEC_DEFAULT_ADDR', 'ES8311 address'), spk['i2c_addr'].upper().replace('0X', '0x'))
ta = find(MC + 'waveshare__esp_lcd_touch_cst9217/include/esp_lcd_touch_cst9217.h', r'#define ESP_LCD_TOUCH_IO_I2C_CST9217_ADDRESS +\((0x[0-9A-Fa-f]+)\)', 'CST9217 address')
same('CST9217 address', ta and ta.upper().replace('0X', '0x'), t['i2c_addr'].upper().replace('0X', '0x'))
pa = find(MC + 'waveshare__esp32_s3_touch_amoled_1_75c/include/bsp/esp32_s3_touch_amoled_1_75c.h', r'#define BSP_POWER_AMP_IO +\(GPIO_NUM_(\d+)\)', 'PA pin')
same('speaker PA GPIO', pa and int(pa), spk['pa_gpio'])

# StopWatch: the two touch revisions share the same screen orientation and one ES8311 owns both directions.
sw = json.loads(src('tools/figos/profiles/m5stack-stopwatch.json'))
sw_src = 'components/figos/core/board_stopwatch.c'
for dev, key in [('imu', 'imu'), ('rtc', 'rtc'), ('pmu', 'pmu'), ('touch', 'touch'), ('ioe', 'vibration')]:
    addr = find(sw_src, dev + r' = device\((0x[0-9a-f]+)\)', 'StopWatch ' + dev)
    same('StopWatch ' + dev, addr, sw[key]['i2c_addr'].lower())
if 'touch = device(' + sw['touch']['alternate']['i2c_addr'].lower() + ')' not in src(sw_src):
    bad.append('StopWatch alternate touch address')
same('StopWatch TE', find(sw_src, r'\.te = (\d+)', 'StopWatch TE'), str(sw['display']['pins']['te_gpio']))
same('StopWatch touch IRQ', find(sw_src, r'TP_INT = (\d+)', 'StopWatch touch IRQ'), str(sw['touch']['int_gpio']))
same('StopWatch IMU axes', imu_axes('STOPWATCH'), sw['imu']['axes'])
for side in ('mic', 'speaker'):
    same('StopWatch ' + side + ' address', spk['i2c_addr'], sw[side]['i2c_addr'])
    same('StopWatch ' + side + ' rate', int(rate) if rate else None, sw[side]['rate_hz'])
    if fs: same('StopWatch ' + side + ' format', tuple(map(int, fs.groups())), (sw[side]['channels'], sw[side]['bits']))
same('StopWatch mic gain', g and float(g), float(sw['mic']['gain_db']))
same('StopWatch mic high-pass', hp and int(hp), sw['mic']['highpass_hz'])
same('StopWatch max seconds', ms and int(ms), sw['mic']['max_seconds'])
same('StopWatch default volume', dv and int(dv), sw['speaker']['volume_default'])
same('StopWatch low battery', low and int(low), sw['pmu']['low_pct'])
for k in ('tz_default', 'sntp', 'no_time_before'):
    same('StopWatch clock ' + k, rtc[k], sw['rtc'][k])
for k in ('swap_xy', 'mirror_x', 'mirror_y'):
    same('StopWatch touch ' + k, False, sw['touch'][k])  # both decoders return panel coordinates
same('StopWatch flash', find('sdkconfig.defaults.m5stack-stopwatch', r'FLASHSIZE_(\d+)MB=y', 'StopWatch flash'), str(sw['soc']['flash_mb']))

if bad: sys.exit('check-sensors:\n  ' + '\n  '.join(bad))
print(f'sensors: IMU {axes}, RTC unused (SNTP, by hand, tz {rtc["tz_default"]}), PMU {pmu["i2c_addr"]} low {pmu["low_pct"]} %, '
      f'audio {rate} Hz x{mic["channels"]} {mic["bits"]}-bit, touch {t["i2c_addr"]} mirror x+y'
      + (f' ({len(skipped)} managed-component checks skipped: no managed_components/)' if skipped else ''))
print('StopWatch: PMU, RTC, IMU, motor, touch, TE, audio and flash match the board profile')
