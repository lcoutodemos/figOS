#!/usr/bin/env python3
"""The board tools with no board: port choice, the flash size check, flash.py's exit codes against a fake ESP-IDF and
esptool, console replies against a fake reader, doctor's verdicts, the profiles' facts. Nothing here opens a port or
touches a running serial reader: FIGOS_NO_READER keeps flash.py off it, and every board dir is a temporary one.
On macOS, Linux and Windows (the fake ESP-IDF is shell scripts and export.sh there, .cmd files and export.ps1 here).
Run: python3 -I tools/board/test_tools.py (make test does)."""
import contextlib, importlib.util, io, json, os, stat, subprocess, sys, tempfile, threading, time

WIN = sys.platform == 'win32'

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(os.path.dirname(here))


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


boards = load('figos_boards', os.path.join(here, 'boards.py'))
doctor = load('figos_doctor', os.path.join(here, 'doctor.py'))
n = 0


def ok(cond, what):
    global n
    n += 1
    if not cond: sys.exit(f'test_tools: FAILED: {what}')


# A release must never offer one board's image under another board's name.
release = load('figos_release', os.path.join(here, 'make-release.py'))
with tempfile.TemporaryDirectory() as t:
    def refuses(board, reason):
        try: release.make(t, t, os.path.join(t, 'merged.bin'), board=board)
        except SystemExit as exc: ok(reason in str(exc), f'release refused for {reason}: {exc}')
        else: ok(False, f'release should refuse {reason}')
    fa = {'app': {'offset': '0x4', 'file': 'app.bin'}, 'flash_settings': {'flash_size': '32MB'}}
    json.dump(fa, open(os.path.join(t, 'flasher_args.json'), 'w'))
    json.dump({}, open(os.path.join(t, 'project_description.json'), 'w'))
    refuses('m5stack-stopwatch', 'missing figos-board.txt')
    open(os.path.join(t, 'figos-board.txt'), 'w').write('m5stack-stopwatch\n')
    refuses('crowpanel-1.28', 'does not match')
    refuses('m5stack-stopwatch', 'does not match the firmware flash size')
    fa['flash_settings']['flash_size'] = '16MB'
    json.dump(fa, open(os.path.join(t, 'flasher_args.json'), 'w'))
    open(os.path.join(t, 'app.bin'), 'wb').write(b'new')
    open(os.path.join(t, 'merged.bin'), 'wb').write(b'....old')
    refuses('m5stack-stopwatch', 'stale merged application')


# ----- ports -----
saved = os.environ.pop('FIGOS_PORT', None)
ok(boards.pick('/dev/x', ['/dev/a', '/dev/b']) == '/dev/x', 'a named port wins')
ok(boards.pick(None, ['/dev/a']) == '/dev/a', 'the only board is taken')
for found, code in ((['/dev/a', '/dev/b'], boards.EXIT_SEVERAL), ([], boards.EXIT_NONE)):
    try: boards.pick(None, found); ok(False, 'pick should refuse')
    except boards.BoardError as e: ok(e.code == code, 'pick refuses with its code')
os.environ['FIGOS_PORT'] = '/dev/env'
ok(boards.pick(None, ['/dev/a', '/dev/b']) == '/dev/env', 'FIGOS_PORT names it')
del os.environ['FIGOS_PORT']
ok(boards.ports('sunos5') == [], 'no ports on an unknown system')
if WIN: ok(all(p.upper().startswith('COM') for p in boards.ports()), 'Windows: COM ports')

# ----- flash size -----
ok(boards.detected_mb('Manufacturer: c8\nDetected flash size: 32MB\n') == 32, 'size read')
ok(boards.detected_mb('Detected flash size: Unknown') is None, 'an unknown size')
ok(boards.needed_mb({'flash_settings': {'flash_size': '32MB'}}) == 32, 'size needed')
ok(boards.flash_refusal(16, 32) and not boards.flash_refusal(32, 32) and not boards.flash_refusal(None, 32), 'refusal')
ok(boards.flash_refusal(32, 16) and 'CrowPanel' in boards.flash_refusal(32, 16) and not boards.flash_refusal(64, 32), 'another board\'s firmware refused')
ok(boards.board_for_mb(16) is None and boards.board_for_mb(32) == 'waveshare-amoled-1.75c' and boards.board_for_mb(4) is None, 'boards by flash size')
ok(boards.board_build_dir('p', 'crowpanel-1.28') == os.path.join('p', 'build-crowpanel') and boards.board_build_dir('p', None) == os.path.join('p', 'build'), 'build folders')


# ----- flash.py, against a fake ESP-IDF -----
FAKE_IDF_PY = r'''import json, os, sys
a = sys.argv[1:]
if os.path.basename(sys.argv[0]).startswith('idf'):
    if os.environ.get('FAKE_BUILD_FAILS'): print('error: nope'); sys.exit(1)
    b = a[a.index('-B') + 1] if '-B' in a else 'build'          # (idf.py -B DIR: relative to its own cwd, the project)
    os.makedirs(b, exist_ok=True)
    marker = os.path.join(b, 'figos-board.txt')
    if not os.path.exists(marker) and not os.environ.get('FAKE_NO_MARKER'):
        open(marker, 'w').write(os.environ.get('FIGOS_BOARD') or 'waveshare-amoled-1.75c')
    mb = '16MB' if os.environ.get('FIGOS_BOARD') in ('crowpanel-1.28', 'm5stack-stopwatch') else '32MB'   # (CMakeLists.txt: the board's sdkconfig)
    mb = os.environ.get('FAKE_BUILD_MB', mb)
    open(os.path.join(b, 'flash_args'), 'w').write(f'--flash_size {mb} 0x0 b.bin\n')
    json.dump({'flash_settings': {'flash_size': mb}}, open(os.path.join(b, 'flasher_args.json'), 'w'))
    print('Project build complete'); sys.exit(0)
open(os.environ['FAKE_LOG'], 'a').write(' '.join(a) + '\n')
if 'flash_id' in a or 'write_flash' in a:
    if os.environ.get('FAKE_NO_ANSWER'): print('Failed to connect'); sys.exit(2)
    if 'flash_id' in a: print('Chip is ESP32-S3 (QFN56) (revision v0.2)\nDetected flash size: ' + os.environ['FAKE_MB'] + 'MB')
if 'read_flash' in a:                                   # the board's partition table: figOS's, or a factory board's
    import struct
    if int(a[-3], 0) == 0x20120:
        model = os.environ.get('FAKE_MODEL')
        data = ('figOS:' + model).encode().ljust(32, b'\0') if model else b'\xff' * 32
    else:
        data = struct.pack('<HBBII16sI', 0x50aa, 0, 0x10, 0x20000, 0x580000, b'ota_0', 0)
        data += struct.pack('<HBBII16sI', 0x50aa, 1, 0x40, 0xf00000, 0x100000, b'figstore', 0)
        data = (b'' if os.environ.get('FAKE_FACTORY') else data).ljust(0xc00, b'\xff')
    if os.environ.get('FAKE_SHORT_READ') == a[-3]: data = data[:1]
    open(a[-1], 'wb').write(data)
'''


def fake_idf(t):
    """An ESP-IDF whose export puts idf.py and python on PATH, both played by FAKE_IDF_PY."""
    os.makedirs(f'{t}/idf/bin')
    open(f'{t}/idf/bin/fake.py', 'w').write(FAKE_IDF_PY)
    if WIN:
        open(f'{t}/idf/export.ps1', 'w').write(f'$env:PATH = "{t}\\idf\\bin;" + $env:PATH\n')
        for name, who in (('idf.py.cmd', 'idf'), ('python.cmd', 'python')):
            # (FAKE_WHO: a .cmd's own name doesn't reach the script as argv[0])
            open(f'{t}/idf/bin/{name}', 'w').write(f'@set FAKE_WHO={who}\r\n@"{sys.executable}" "%~dp0fake.py" %*\r\n')
        src = open(f'{t}/idf/bin/fake.py').read().replace("os.path.basename(sys.argv[0]).startswith('idf')", "os.environ.get('FAKE_WHO') == 'idf'")
        open(f'{t}/idf/bin/fake.py', 'w').write(src)
        return
    open(f'{t}/idf/export.sh', 'w').write(f'export PATH="{t}/idf/bin:$PATH"\n')
    for name in ('idf.py', 'python'):
        p = f'{t}/idf/bin/{name}'
        open(p, 'w').write(f'#!{sys.executable}\n' + FAKE_IDF_PY)
        os.chmod(p, os.stat(p).st_mode | stat.S_IEXEC)


def flash(t, cwd=None, **env):
    os.makedirs(f'{t}/proj', exist_ok=True)
    log = f'{t}/calls.log'
    open(log, 'w').close()
    e = {**os.environ, 'IDF_PATH': f'{t}/idf', 'FIGOS_BOARD_DIR': f'{t}/board', 'FIGOS_NO_READER': '1', 'FIGOS_PORT': '/dev/fake',
         'FAKE_LOG': log, 'FAKE_MB': '32', 'FIGOS_PY': sys.executable, **env}
    r = subprocess.run([sys.executable, os.path.join(here, 'flash.py'), f'{t}/proj'], capture_output=True, text=True, env=e, timeout=120, cwd=cwd)
    return r.returncode, r.stdout + r.stderr, open(log).read()


with tempfile.TemporaryDirectory() as t:
    fake_idf(t)
    rc, out, calls = flash(t)
    ok(rc == 0 and 'write_flash' in calls and '-p /dev/fake' in calls and 'Type yes' not in out, f'a good flash exits 0: {out}')
    # the first flash (no figOS table on the board): told what is overwritten, refused with no terminal to say yes in
    rc, out, calls = flash(t, FAKE_FACTORY='1')
    ok(rc == boards.EXIT_UNCONFIRMED and 'write_flash' not in calls and 'no figOS partition table' in out
       and 'ESP32-S3 (QFN56)' in out and '32 MB' in out and 'read_flash 0 ALL' in out, f'a first flash asks first: {rc} {out}')
    rc, out, calls = flash(t, FAKE_FACTORY='1', FIGOS_YES='1')
    ok(rc == 0 and 'write_flash' in calls, f'a first flash with --yes: {rc} {out}')
    # FIGOS_IDF_BUILD_DIR relative: the project's folder, as idf.py -B reads it (run from another folder)
    os.makedirs(f'{t}/elsewhere', exist_ok=True)
    rc, out, calls = flash(t, cwd=f'{t}/elsewhere', FIGOS_IDF_BUILD_DIR='build-rel')
    ok(rc == 0 and 'write_flash' in calls and os.path.isfile(f'{t}/proj/build-rel/flash_args'), f'a relative FIGOS_IDF_BUILD_DIR is the project\'s: {rc} {out}')
    rc, out, calls = flash(t, FAKE_MB='16')
    ok(rc == boards.EXIT_FLASH_SIZE and 'write_flash' not in calls and 'needs 32 MB' in out, f'16 MB refused, nothing written: {rc} {out}')
    rc, out, calls = flash(t, FAKE_MB='16', FAKE_BUILD_MB='16MB', FAKE_NO_MARKER='1', FIGOS_IDF_BUILD_DIR='build-product')
    ok(rc == 0 and 'write_flash' in calls and '0x20120' not in calls, f'single-board 16 MB project: {rc} {out}')
    # the board told apart by its chip, for a project that has boards (figOS: FIGOS_BOARD in its CMakeLists.txt)
    open(f'{t}/proj/CMakeLists.txt', 'w').write('if(NOT FIGOS_BOARD AND DEFINED ENV{FIGOS_BOARD})\n')
    rc, out, calls = flash(t, FAKE_MB='16')
    ok(rc == boards.EXIT_FLASH_SIZE and '--board m5stack-stopwatch' in out and '--board crowpanel-1.28' in out
       and 'write_flash' not in calls and not os.path.exists(f'{t}/proj/build-crowpanel')
       and not os.path.exists(f'{t}/proj/build-m5stack-stopwatch'), f'ambiguous 16 MB refused: {rc} {out}')
    for bid, folder in [('crowpanel-1.28', 'build-crowpanel'), ('m5stack-stopwatch', 'build-m5stack-stopwatch')]:
        rc, out, calls = flash(t, FAKE_MB='16', FIGOS_BOARD=bid)
        ok(rc == 0 and os.path.isfile(f'{t}/proj/{folder}/flash_args') and 'write_flash' in calls, f'explicit {bid}: {rc} {out}')
        rc, out, calls = flash(t, FAKE_MB='16', FIGOS_BOARD=bid, FAKE_MODEL=bid)
        ok(rc == 0 and '0x20120' in calls and 'write_flash' in calls, f'matching installed {bid}: {rc} {out}')
        other = 'm5stack-stopwatch' if bid == 'crowpanel-1.28' else 'crowpanel-1.28'
        rc, out, calls = flash(t, FAKE_MB='16', FIGOS_BOARD=bid, FAKE_MODEL=other, FIGOS_YES='1')
        ok(rc == boards.EXIT_FLASH_SIZE and 'different board' in out and 'write_flash' not in calls, f'{other} refused {bid} with --yes')
    for offset in ('0x8000', '0x20120'):
        rc, out, calls = flash(t, FAKE_MB='16', FIGOS_BOARD='m5stack-stopwatch', FAKE_SHORT_READ=offset, FIGOS_YES='1')
        ok(rc == boards.EXIT_FLASH_SIZE and 'write_flash' not in calls, f'incomplete read at {offset} refused')
    rc, out, calls = flash(t, FAKE_MB='16', FIGOS_BOARD='m5stack-stopwatch', FIGOS_IDF_BUILD_DIR='build-unmarked', FAKE_NO_MARKER='1')
    ok(rc != 0 and 'missing board identity' in out and 'write_flash' not in calls, 'unmarked StopWatch build refused')
    rc, out, calls = flash(t, FAKE_NO_ANSWER='1')
    ok(rc != 0 and 'Select --board' in out and 'write_flash' not in calls, 'unknown model requires an explicit board')
    rc, out, calls = flash(t, FAKE_MB='16', FIGOS_BOARD='m5stack-stopwatch', FIGOS_IDF_BUILD_DIR='build-crowpanel')
    ok(rc != 0 and 'different board' in out and 'write_flash' not in calls, 'same size, wrong build refused')
    rc, out, calls = flash(t)
    ok(rc == 0 and '1.75C' in out and 'write_flash' in calls, f'a 32 MB board is the 1.75C: {rc} {out}')
    rc, out, calls = flash(t, FIGOS_BOARD='crowpanel-1.28')
    ok(rc == boards.EXIT_FLASH_SIZE and 'write_flash' not in calls and 'is the Waveshare' in out and calls.count('flash_id') == 1,
       f'the CrowPanel named, the 1.75C on USB: refused, nothing written: {rc} {out}')
    rc, out, calls = flash(t, FIGOS_BOARD='nope')
    ok(rc == 1 and 'no such board' in out and not calls, f'an unknown board: {rc} {out}')
    rc, out, calls = flash(t, FAKE_MB='8')
    ok(rc == 1 and 'none figOS supports' in out and 'write_flash' not in calls, f'an 8 MB board: none of ours: {rc} {out}')
    os.remove(f'{t}/proj/CMakeLists.txt')
    rc, out, calls = flash(t, FAKE_NO_ANSWER='1', FAKE_WAIT='0')
    ok(rc == 1 and 'FAILED' in out, f'no answer exits nonzero: {rc} {out}')
    rc, out, calls = flash(t, FAKE_BUILD_FAILS='1')
    ok(rc == 1 and 'nothing flashed' in out and not calls, f'a failed build exits nonzero: {rc}')
    rc, out, calls = flash(t, IDF_PATH=f'{t}/none')
    ok(rc == 1 and 'doctor' in out, f'no ESP-IDF says what to do: {rc} {out}')
    if not WIN:                     # (the wrapper the docs name: the same exit codes)
        e = {**os.environ, 'IDF_PATH': f'{t}/idf', 'FIGOS_BOARD_DIR': f'{t}/board', 'FIGOS_NO_READER': '1', 'FIGOS_PORT': '/dev/fake',
             'FAKE_LOG': f'{t}/calls.log', 'FAKE_MB': '16', 'FIGOS_PY': sys.executable}
        r = subprocess.run([os.path.join(here, 'flash.sh'), f'{t}/proj'], capture_output=True, text=True, env=e, timeout=120)
        ok(r.returncode == boards.EXIT_FLASH_SIZE, f'flash.sh is flash.py: {r.returncode}')


# ----- the console: replies that are the command's own -----
class FakeReader(threading.Thread):
    """Plays tools/board/serial.py and the firmware: lines from the inbox, replies appended to the log."""
    def __init__(self, d, reply):
        super().__init__(daemon=True)
        self.d, self.reply, self.lines = d, reply, []
        self.inbox = boards.Inbox(f'{d}/serial.in')
        self.log = open(f'{d}/serial.log', 'ab', buffering=0)
        self.stop = False
    def run(self):
        buf = b''
        while not self.stop:
            buf += self.inbox.read()
            while b'\n' in buf:
                line, buf = buf.split(b'\n', 1)
                self.lines.append(line.decode())
                out = self.reply(line.decode())
                if out: self.log.write(out.encode())
            time.sleep(0.01)


def console(reply, f, stale=''):
    with tempfile.TemporaryDirectory() as d:
        open(f'{d}/serial.log', 'w').write(stale)
        r = FakeReader(d, reply)
        r.start()
        try: return f(d)
        finally: r.stop = True; r.join(); r.inbox.close(); r.log.close()


def firmware(line, ok_set=True):
    w = line.split(' ')
    if w[0] == 'get': return f'@OK {w[1]} (not set)\n'
    if w[0] == 'set': return f'@OK set {w[1]}\n' if ok_set else f'@ERR set {w[1]}\n'
    return '@OK info {}\n' if w[0] == 'info' else ''


ok(console(firmware, lambda d: boards.set_setting(d, 'ssid', 'Home net')) is True, 'set confirmed')
ok(console(lambda l: firmware(l, False), lambda d: boards.set_setting(d, 'ssid', 'x'), '@OK set ssid\n') is False,
   'a refusal counts, whatever old text says')
def silent_set(d):
    try: boards.set_setting(d, 'ssid', 'x', timeout=2.2); return 'answered'
    except boards.BoardError: return 'none'
ok(console(lambda l: firmware(l) if l.startswith('get') else '', silent_set, '@OK set ssid\n' * 3) == 'none', 'old log text is no answer')
ok(console(firmware, lambda d: boards.exchange(d, 'info')).startswith('@OK info'), 'a reply')
ok(console(firmware, lambda d: boards.exchange(d, 'info'), '@OK older reply\n').startswith('@OK info'), 'not an old reply')
def noack(d):
    try: boards.exchange(d, 'set a b\nreboot'); return False
    except boards.BoardError: return True
ok(console(firmware, noack), 'a line break can\'t add a command')
with tempfile.TemporaryDirectory() as d:
    try: boards.fifo_write(f'{d}/serial.in', 'x\n', timeout=0.1); ok(False, 'no FIFO')
    except boards.BoardError: ok(True, 'no FIFO')
    gone = boards.Inbox(f'{d}/serial.in')                      # a reader that went away and left its inbox behind
    if WIN:
        port = open(f'{d}/serial.in').read()
        gone.close(); open(f'{d}/serial.in', 'w').write(port)
    else: gone.close()
    t0 = time.time()
    try: boards.fifo_write(f'{d}/serial.in', 'x\n', timeout=0.2); ok(False, 'no reader')
    except boards.BoardError: ok(time.time() - t0 < 4, 'no reader never hangs')

# ----- doctor -----
res = []
add = lambda name, state, detail, fix=None: res.append((name, state, fix))
with tempfile.TemporaryDirectory() as t:
    os.environ['IDF_PATH'] = t
    doctor.check_idf(add)
    ok(res[-1][1] == doctor.FAIL and 'git clone -b v5.5.2' in res[-1][2], 'no ESP-IDF: the install command')
    open(f'{t}/version.txt', 'w').write('v5.4.1\n')
    doctor.check_idf(add)
    ok(res[-1][1] == doctor.FAIL and 'checkout v5.5.2' in res[-1][2], 'the wrong ESP-IDF: the checkout command')
    del os.environ['IDF_PATH']
ok(doctor.check_board(add, None, False, []) is None and res[-1][1] == doctor.WARN, 'no board is only a warning')
ok(doctor.check_board(add, None, False, ['/dev/a', '/dev/b']) is None and res[-1][1] == doctor.FAIL and '--port /dev/a' in res[-1][2], 'several boards ask')
with tempfile.TemporaryDirectory() as t:
    f = os.path.join(t, 'port')
    open(f, 'w').close()
    ok(doctor.check_board(add, f, False, []) == f and res[-1][1] == doctor.OK, 'a named port')
    if not WIN and os.getuid() != 0:
        os.chmod(f, 0)
        ok(doctor.check_board(add, f, False, []) is None and 'dialout' in res[-1][2], 'no permission: the group')
ok(doctor.check_board(add, 'COM250', False, []) is None and res[-1][1] == doctor.FAIL, 'a port that is not there')
# the verdict: the simulator needs no ESP-IDF; --board makes the board's part count too
saved = (doctor.check_python, doctor.check_tools, doctor.check_node, doctor.check_board)
doctor.check_python = doctor.check_node = lambda add: None
doctor.check_board = lambda add, *a: None
with tempfile.TemporaryDirectory() as t, contextlib.redirect_stdout(io.StringIO()) as out:
    os.environ['IDF_PATH'] = t
    doctor.check_tools = lambda add: add('clang, make', doctor.OK, 'clang')
    ok(doctor.main([]) == 0 and 'simulator is ready' in out.getvalue() and 'needed only to build for a board' in out.getvalue(),
       'no ESP-IDF: the simulator is ready, exit 0')
    ok(doctor.main(['--board']) == 1, 'no ESP-IDF with --board: exit 1')
    doctor.check_tools = lambda add: add('clang, make', doctor.FAIL, 'not found', 'xcode-select --install')
    ok(doctor.main([]) == 1 and 'simulator is not ready' in out.getvalue(), 'no compiler: exit 1')
    del os.environ['IDF_PATH']
doctor.check_python, doctor.check_tools, doctor.check_node, doctor.check_board = saved

# ----- the profiles -----
profs = {}
pdir = os.path.join(root, 'tools/figos/profiles')
for f in sorted(n for n in os.listdir(pdir) if n.endswith('.json')):
    j = json.load(open(os.path.join(pdir, f)))
    profs[j['id']] = j
    ok(isinstance(j.get('supported'), bool), f'{f}: says whether it is supported')
    if not j['supported']: ok(j['status'].startswith('unsupported'), f'{f}: labelled unsupported')
sup = [p for p in profs.values() if p['supported']]
ok(sorted(p['id'] for p in sup) == ['crowpanel-1.28', 'm5stack-stopwatch', 'waveshare-amoled-1.75c'], 'three supported boards')
p = profs['waveshare-amoled-1.75c']
c = profs['crowpanel-1.28']
ok(c['soc']['flash_mb'] == 16 and 'knob' in c['caps'] and 'leds' in c['caps'] and 'imu' not in c['caps'], 'the CrowPanel: 16 MB, a knob and LEDs, no IMU')
ok(p['soc']['flash_mb'] == 32 and not any('RTC' in s for s in p['sensors']) and p['rtc']['present'] is False, 'the 1.75C: 32 MB, no RTC')
ok(set(p['unverified']) == {'speaker', 'charging', 'touch_edges'}, 'what is unverified is listed')

# ----- capture: the firmware's encoder, against the decoder -----
cap = load('figos_capture', os.path.join(here, 'capture.py'))


def codec_roundtrip():
    import random, shutil, struct
    cc = shutil.which('cc')
    if not cc: return                                    # (make test has one)
    with tempfile.TemporaryDirectory() as t:
        subprocess.check_call([cc, '-O1', '-o', f'{t}/stopwatch', os.path.join(here, 'test_stopwatch.c'), '-lm'])
        subprocess.check_call([f'{t}/stopwatch'])
        subprocess.check_call([cc, '-O1', '-o', f'{t}/codec', os.path.join(here, 'test_codec.c'), '-lm'])
        rnd = random.Random(7)
        img = bytearray(466 * 466 * 2)
        for y in range(466):                             # a dithered flat, runs, noise
            for x in range(466):
                v = (0x4208 + ((x & 3) ^ (y & 3))) if y < 200 else (0xF800 if x < 233 else 0) if y < 300 else rnd.getrandbits(16)
                img[(y * 466 + x) * 2:(y * 466 + x) * 2 + 2] = struct.pack('<H', ((v & 255) << 8) | (v >> 8))
        out = subprocess.run([f'{t}/codec'], input=bytes(img), capture_output=True, check=True).stdout
        i, z = 0, {}
        while i < len(out):
            y, a, b, c = struct.unpack('<4H', out[i:i + 8])
            ok(c <= 2 * 466 + 466 // 128 + 2, 'SHOT_ROW_MAX holds')
            z[y] = (a, b, out[i + 8:i + 8 + c]); i += 8 + c
        ok(len(z) == 466, 'every row')
        rows = cap.rows_from_z(z)
        bad = 0
        for y in range(466):
            a, b, _ = z[y]
            for x in range(a, b):
                w = struct.unpack('>H', img[(y * 466 + x) * 2:(y * 466 + x) * 2 + 2])[0]
                if bytes(rows[y][x * 3:x * 3 + 3]) != cap.rgb_of(w): bad += 1
            ok(rows[y][:a * 3] == bytes(a * 3), 'outside its span a row is black')
        ok(bad == 0, f'the codec round trip: {bad} pixels differ')
        flat = sum(len(v[2]) for k, v in z.items() if k < 200)
        ok(flat < 20000, f'a dithered flat costs little: {flat}')


codec_roundtrip()


# ----- the capture loop, against tools/board/fake_board.py -----
def fake(*opts, run):
    with tempfile.TemporaryDirectory() as d:
        env = {**os.environ, 'FIGOS_BOARD_DIR': d}
        p = subprocess.Popen([sys.executable, '-I', os.path.join(here, 'fake_board.py'), *opts], env=env)
        try:
            t0 = time.time()
            while not os.path.exists(f'{d}/serial.pid') and time.time() - t0 < 5: time.sleep(0.02)
            time.sleep(0.1)
            run(d, env)
        finally:
            p.terminate(); p.wait()


def capture_loop(d, env):
    pic = cap.shot(d)
    ok(pic.source == 'panel' and len(pic.rows) == 466 and len(pic.rows[0]) == 466 * 3, 'a panel shot')
    ok(pic.rows[0][:30] == bytes(30) and pic.rows[233][233 * 3:233 * 3 + 3] != b'\0\0\0', 'through the glass')
    ok(cap.shot(d, 'fb').source == 'fb', 'a frame-buffer shot')
    png = f'{d}/a.png'
    cap.write_png(png, pic.rows)
    w, h, rows = cap.read_png(png)
    ok((w, h) == (466, 466) and rows == pic.rows, 'PNG round trip')
    r = cap.compare(pic.rows, rows)
    ok(r['ok'] and r['differ'] == 0 and r['box'] is None, 'a picture equals itself')
    other = [bytes(466 * 3)] * 466
    r = cap.compare(pic.rows, other, diff=f'{d}/d.png')
    ok(not r['ok'] and r['percent'] > 50 and os.path.getsize(f'{d}/d.png') > 100, 'different pictures fail, with a diff')
    pics = cap.burst(d, 4)
    ok(len(pics) == 4 and pics[0].source == 'burst' and pics[0].rows != pics[3].rows and pics[3].at > pics[0].at, 'a burst')
    cap.sheet(f'{d}/s.png', [p.rows for p in pics], 2)
    ok(cap.read_png(f'{d}/s.png')[0] > 466, 'a sheet')
    # the same verbs from the command line
    fig = os.path.join(root, 'bin', 'figos')
    def dev(*w):
        r = subprocess.run([sys.executable, fig, 'dev', '--target', 'board', *w], env=env, capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr
    rc, out = dev('shot', 'one')
    ok(rc == 0 and os.path.exists(out.split()[1]), f'dev shot: {out}')
    rc, out = dev('sweep', 'pill', '233', '100', '233', '300', '3', '--settle', '0.01')
    ok(rc == 0 and '.sweep.png' in out and out.count('pill-0') == 4, f'dev sweep: {out}')
    a, b = [cap.read_png(p)[2] for p in out.split()[-2:]]
    ok(a != b, 'a held finger moved the picture')
    rc, out = dev('sweep', 'st', '--states', 'tap 10 10;home|open x', '--settle', '0.01')
    ok(rc == 0 and out.count('st-0') == 2, f'dev sweep --states: {out}')
    rc, out = dev('film', 'f', '3')
    ok(rc == 0 and '3 frames' in out, f'dev film: {out}')
    rc, out = dev('compare', png)
    ok(rc == 0 and '"ok": true' in out or 'percent' in out, f'dev compare: {out}')


fake(run=capture_loop)
def damaged(d, env):
    ok(len(cap.shot(d).rows) == 466, 'damaged rows are asked for again')
fake('--damage', '5', run=damaged)
def older(d, env):
    pic = cap.shot(d)
    ok(pic.source == 'fb' and len(pic.rows) == 466, 'firmware with no shadow still gives a shot, and says which')
fake('--legacy', run=older)
print(f'test_tools: {n} checks passed')
