#!/usr/bin/env python3
"""What the board tools share: which USB port is the board, what a flash chip has room for, and a console exchange
whose reply is known to be this command's.

Nothing here opens a serial port. Ports are found by listing the system's devices (macOS /dev/cu.usbmodem*, Linux
/dev/ttyACM*, with Espressif's USB id from sysfs, Windows COMn, with Espressif's USB id from the registry), and the
console goes through the serial reader's inbox (serial.in: a FIFO on macOS and Linux, a localhost TCP port on Windows,
which has no FIFOs) and log (tools/board/serial.py).

It also holds what differs between the systems for every tool here: whether a pid runs, stopping one, starting a
detached process, ESP-IDF's environment and Python, and the simulator's control socket.

  boards.py ports                       the ports found, one a line
  boards.py pick [PORT]                 the port to use: PORT, FIGOS_PORT, or the only one found (exit 2 when there are
                                        several and none was named, 3 when there are none)
  boards.py check-flash ARGS OUT        exit 4 when the chip in esptool's flash_id output OUT is smaller than the
                                        build's flasher_args.json ARGS needs
"""
import glob, json, os, re, secrets, socket, subprocess, sys, time

ESPRESSIF_VID = 0x303a        # the ESP32-S3's built-in USB serial: 303a:1001
EXIT_SEVERAL, EXIT_NONE, EXIT_FLASH_SIZE, EXIT_UNCONFIRMED = 2, 3, 4, 5
WIN = sys.platform == 'win32'


class BoardError(Exception):
    """Something the person has to fix; str() says how."""
    code = 1


def _sysfs_vid(dev):
    """Linux: the USB vendor id of /dev/ttyACM0, from sysfs, or None."""
    p = f'/sys/class/tty/{os.path.basename(dev)}/device/../idVendor'
    try: return int(open(p).read().strip(), 16)
    except (OSError, ValueError): return None


def _win_ports():
    """Windows: the COM ports present now (HARDWARE\\DEVICEMAP\\SERIALCOMM) that belong to an Espressif USB device
    (Enum\\USB\\VID_303A&…\\…\\Device Parameters\\PortName), e.g. ['COM6']."""
    import winreg
    def subkeys(k):
        i = 0
        while True:
            try: yield winreg.EnumKey(k, i)
            except OSError: return
            i += 1
    present = _win_present()
    if not present: return []
    esp = set()
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'SYSTEM\CurrentControlSet\Enum\USB') as usb:
            for dev in subkeys(usb):
                if not dev.upper().startswith(f'VID_{ESPRESSIF_VID:04X}&'): continue
                with winreg.OpenKey(usb, dev) as dk:
                    for inst in subkeys(dk):
                        try:
                            with winreg.OpenKey(dk, inst + r'\Device Parameters') as pk:
                                esp.add(str(winreg.QueryValueEx(pk, 'PortName')[0]).upper())
                        except OSError: pass
    except OSError: pass
    return sorted(present & esp, key=lambda p: int(re.sub(r'\D', '', p) or 0))


def ports(platform=None):
    """The ports a board can be on, sorted. On Linux and Windows a device whose USB id isn't Espressif's is left out.
    pyserial is never imported here: this folder's serial.py has the same name, and importing it starts the reader."""
    platform = platform or sys.platform
    if platform == 'darwin': return sorted(glob.glob('/dev/cu.usbmodem*'))
    if platform == 'win32': return _win_ports() if WIN else []
    if not platform.startswith('linux'): return []
    return [p for p in sorted(glob.glob('/dev/ttyACM*')) if _sysfs_vid(p) in (None, ESPRESSIF_VID)]


def port_exists(port):
    """Whether a named port is there: a device file on macOS and Linux, a present COM port on Windows."""
    if WIN and re.fullmatch(r'(?i)(\\\\\.\\)?COM\d+', port): return port.upper().split('\\')[-1] in _win_present()
    return os.path.exists(port)


def _win_present():
    """Windows: the serial ports present now, e.g. {'COM3', 'COM6'}."""
    import winreg
    out = set()
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'HARDWARE\DEVICEMAP\SERIALCOMM') as k:
            i = 0
            while True:
                try: out.add(str(winreg.EnumValue(k, i)[1]).upper())
                except OSError: break
                i += 1
    except OSError: pass
    return out


# ----- processes: the same on every system -----

def pid_alive(pid):
    """Whether process pid runs. (On Windows os.kill(pid, 0) is no test: signal 0 is CTRL_C_EVENT there.)"""
    try: pid = int(pid)
    except (TypeError, ValueError): return False
    if pid <= 0: return False
    if WIN:
        import ctypes
        k = ctypes.windll.kernel32
        h = k.OpenProcess(0x1000, False, pid)              # PROCESS_QUERY_LIMITED_INFORMATION
        if not h: return False
        code = ctypes.c_ulong()
        try: return bool(k.GetExitCodeProcess(h, ctypes.byref(code))) and code.value == 259   # STILL_ACTIVE
        finally: k.CloseHandle(h)
    try: os.kill(pid, 0); return True
    except PermissionError: return True
    except OSError: return False


def pid_file_alive(path):
    try: return pid_alive(open(path).read().strip())
    except OSError: return False


def pid_stop(pid):
    """Stops process pid (SIGTERM; TerminateProcess on Windows). Quietly does nothing when it has gone."""
    try: os.kill(int(pid), 15)
    except (OSError, ValueError, TypeError): pass


def stop_readers(port=None):
    """Stops the serial readers (tools/board/serial.py) on port: the ones holding it open (lsof), so another board's
    reader on another port keeps running (two boards on one computer). No port, or no lsof: every reader (macOS,
    Linux). True when one was stopped. (Windows: the reader in the pid file is all; the caller stops it.)"""
    if WIN: return False
    import shutil
    if port and shutil.which('lsof'):
        pids = [pid for pid in subprocess.run(['lsof', '-t', port], capture_output=True, text=True).stdout.split()
                if 'tools/board/serial.py' in subprocess.run(['ps', '-o', 'command=', '-p', pid], capture_output=True, text=True).stdout]
        for pid in pids: pid_stop(pid)
        return bool(pids)
    return subprocess.run(['pkill', '-f', 'tools/board/serial.py'], capture_output=True).returncode == 0


def spawn_detached(cmd, env=None, cwd=None):
    """A process that outlives the tool that started it, with no console and nothing to read from it."""
    kw = dict(stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env, cwd=cwd)
    if WIN:
        kw['creationflags'] = 0x00000008 | 0x00000200 | 0x08000000   # DETACHED_PROCESS, NEW_PROCESS_GROUP, NO_WINDOW
        kw['close_fds'] = True
    else:
        kw['start_new_session'] = True
    return subprocess.Popen(cmd, **kw)


# ----- ESP-IDF: its folder, Python and environment, on every system -----

def idf_path(): return os.environ.get('IDF_PATH') or os.path.expanduser(os.path.join('~', 'esp', 'esp-idf'))


def idf_python(pattern='idf5.5_*'):
    """ESP-IDF's own Python (it has esptool and pyserial), or None."""
    base = os.environ.get('IDF_TOOLS_PATH') or os.path.expanduser(os.path.join('~', '.espressif'))
    rel = os.path.join('Scripts', 'python.exe') if WIN else os.path.join('bin', 'python')
    found = sorted(glob.glob(os.path.join(base, 'python_env', pattern, rel)))
    return found[-1] if found else None


def idf_export_script(path=None):
    """ESP-IDF's export script for this system: export.ps1 on Windows, export.sh elsewhere."""
    return os.path.join(path or idf_path(), 'export.ps1' if WIN else 'export.sh')


def idf_env(path=None, base=None):
    """The environment ESP-IDF's export script makes (PATH with idf.py, the compilers and its Python), as a dict;
    raises BoardError when there's no ESP-IDF or its export fails."""
    script = idf_export_script(path)
    if not os.path.isfile(script): raise BoardError(f'no ESP-IDF at {os.path.dirname(script)}: bin/figos doctor says how to install it')
    base = dict(base if base is not None else os.environ)
    marker = '----figos-env----'
    dump = 'import os,json;print(json.dumps(dict(os.environ)))'      # (no spaces: no quoting on either shell)
    if WIN:
        for k in ('MSYSTEM', 'MSYSTEM_PREFIX', 'MINGW_PREFIX'): base.pop(k, None)   # (ESP-IDF refuses to export inside MSYS)
        # (no ErrorActionPreference=Stop: export.ps1 writes warnings that aren't failures; what counts is idf.py after it)
        ps = (f". '{script}' *> $null; if (-not (Get-Command idf.py -ErrorAction SilentlyContinue)) {{ exit 3 }}; "
              f"Write-Output '{marker}'; & '{sys.executable}' -I -c '{dump}'")
        cmd = ['powershell', '-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-Command', ps]
    else:
        cmd = ['bash', '-c', f'. "{script}" >/dev/null 2>&1 && echo {marker} && "{sys.executable}" -I -c \'{dump}\'']
    r = subprocess.run(cmd, capture_output=True, env=base)
    out = r.stdout.decode('utf-8', 'replace')
    if r.returncode or marker not in out: raise BoardError(f'ESP-IDF\'s {os.path.basename(script)} failed: bin/figos doctor says what\'s wrong')
    try: return json.loads(out.split(marker, 1)[1].strip().splitlines()[-1])
    except (ValueError, IndexError): raise BoardError(f'ESP-IDF\'s {os.path.basename(script)} gave no environment')


def which(name, env):
    """A program on env's PATH (with Windows' extensions: idf.py finds idf.py.exe), or None."""
    import shutil
    return shutil.which(name, path=env.get('PATH') or env.get('Path'))


# ----- the simulator's control socket: a Unix socket, or on Windows a file naming a localhost TCP port -----

def ctl_connect(path, timeout):
    """A connected socket to the simulator's control socket at path. On Windows (no AF_UNIX in Python there) the
    simulator writes `tcp PORT` into that file and listens on 127.0.0.1:PORT."""
    if WIN or (os.path.isfile(path) and _tcp_port(path)):
        port = _tcp_port(path)
        if not port: raise OSError(f'no simulator at {path}')
        s = socket.create_connection(('127.0.0.1', port), timeout=timeout)
    else:
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(timeout)
        s.connect(path)
    s.settimeout(timeout)
    return s


def _tcp_port(path):
    try:
        w = open(path).read().split()
        return int(w[1]) if len(w) >= 2 and w[0] == 'tcp' else None
    except (OSError, ValueError, UnicodeDecodeError): return None


def _tcp_token(path):
    """The token the reader wrote beside its port: a client sends it first, so only someone who can read the file
    (the user) can type into the board."""
    try:
        w = open(path).read().split()
        return w[2] if len(w) >= 3 and w[0] == 'tcp' else ''
    except (OSError, UnicodeDecodeError): return ''


def pick(explicit=None, found=None):
    """The port: the one named (--port, FIGOS_PORT), or the only one found. Never the first of several."""
    named = explicit or os.environ.get('FIGOS_PORT')
    if named: return named
    found = ports() if found is None else found
    if len(found) == 1: return found[0]
    if not found:
        e = BoardError('no board on USB (is it on, and the cable a data cable?); bin/figos doctor checks the rest')
        e.code = EXIT_NONE
    else:
        e = BoardError('several boards on USB: ' + ', '.join(found) + '; choose one with --port PORT or FIGOS_PORT=PORT')
        e.code = EXIT_SEVERAL
    raise e


# ----- flash size -----

def detected_chip(esptool_output):
    """The chip esptool connected to ("ESP32-S3 (QFN56) (revision v0.2)"), None when its output doesn't say."""
    m = re.search(r'Chip is (.+)', esptool_output)
    return m.group(1).strip() if m else None


def table_offsets(b):
    """Partition label to offset, empty for an erased chip or a non-ESP table."""
    out = {}
    for i in range(0, len(b) - 31, 32):
        e = b[i:i + 32]
        if e[:2] != b'\xaa\x50': break
        out[e[12:28].rstrip(b'\0').decode('utf-8', 'replace')] = int.from_bytes(e[4:8], 'little')
    return out


def installed_refusal(board, app, read):
    """The IDF custom descriptor follows the image, segment and app headers. Older images have no tag."""
    tag = read(app + 0x120, 32)
    if tag is None: return 'Could not read the installed firmware model. Nothing was written.'
    if tag.startswith(b'figOS:') and tag.rstrip(b'\0') != b'figOS:' + board.encode():
        return f'The installed firmware is for a different board than {board}. Check the model or see docs/recovery.md. Nothing was written.'


def detected_mb(esptool_output):
    """The chip's size in MB from esptool's flash_id output, None when it can't say."""
    m = re.search(r'Detected flash size:\s*(\d+)\s*(MB|KB)', esptool_output)
    if not m: return None
    return int(m.group(1)) if m.group(2) == 'MB' else int(m.group(1)) / 1024


def needed_mb(flasher_args):
    """The size the build was made for, from flasher_args.json's flash_settings ("32MB"), None when it has none."""
    m = re.fullmatch(r'(\d+)MB', str(flasher_args.get('flash_settings', {}).get('flash_size', '')))
    return int(m.group(1)) if m else None


# ----- which board: the supported profiles (tools/figos/profiles), flash sizes may overlap -----
DEFAULT_BOARD = 'waveshare-amoled-1.75c'
PROFILES = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'figos', 'profiles')


def supported_boards():
    """{id: profile} for the boards figOS builds for."""
    out = {}
    for f in sorted(glob.glob(os.path.join(PROFILES, '*.json'))):
        j = json.load(open(f, encoding='utf-8'))
        if j.get('supported'): out[j['id']] = j
    return out


def board_name(bid):
    return supported_boards().get(bid, {}).get('name', bid)


def boards_for_mb(mb):
    return [b for b, j in supported_boards().items() if j['soc'].get('flash_mb') == mb]


def board_for_mb(mb):
    """The supported board with a flash chip of mb MB (the 1.75C has 32, two boards share 16), None when none or several do."""
    hits = boards_for_mb(mb)
    return hits[0] if len(hits) == 1 else None


def board_build_dir(project, bid):
    """The default board builds in PROJECT/build; another in its own (build-crowpanel: its own sdkconfig, CMakeLists.txt)."""
    return os.path.join(project, 'build' if bid in (None, DEFAULT_BOARD) else 'build-' + re.sub(r'-[\d.]+$', '', bid))


def project_has_boards(project):
    """A project whose CMakeLists.txt picks the board from FIGOS_BOARD (figOS itself; a product's firmware may build for one board only)."""
    try: return 'FIGOS_BOARD' in open(os.path.join(project, 'CMakeLists.txt'), encoding='utf-8').read()
    except OSError: return False


def build_refusal(build, board):
    """The two 16 MB builds have the same layout. Older builds predate StopWatch support."""
    marker = os.path.join(build, 'figos-board.txt')
    if os.path.isfile(marker):
        if open(marker).read().strip() != (board or DEFAULT_BOARD):
            return 'the build folder belongs to a different board. Use a separate build folder. Nothing was written.'
    elif board == 'm5stack-stopwatch':
        return 'missing board identity. Reconfigure the StopWatch build. Nothing was written.'
    return None


def flash_refusal(have, need):
    """Why this build can't go on this chip (a sentence), or None. An unknown size isn't a refusal: esptool's own
    size checks still apply. A chip bigger than the build is refused too when it is another supported board's (a
    CrowPanel build on the 1.75C): the firmware would boot and drive pins that board doesn't have."""
    if have is None or need is None or have == need: return None
    there, built = board_for_mb(have), boards_for_mb(need)
    if have > need and not (boards_for_mb(have) and built): return None
    if have < need:
        why = f'this firmware needs {need} MB of flash and this board has {have:g} MB. Its partitions end past the chip, so it would not boot'
    else:
        names = ' or '.join(map(board_name, built))
        actual = ' or '.join(map(board_name, boards_for_mb(have)))
        why = f'this firmware is for the {names} and this board, with {have:g} MB of flash, is the {actual}'
    hint = f' (bin/figos-board flash finds the board itself; --board {there} names it)' if there else ''
    names = ', '.join(f'{j["name"]} ({j["soc"]["flash_mb"]} MB)' for j in supported_boards().values())
    return f'refused: {why}{hint}. figOS supports {names}: tools/figos/profiles. Nothing was written.'


# ----- the console, through the serial reader -----

def fifo_write(fifo, text, timeout=3.0):
    """Into the reader's inbox (serial.in). Never hangs on a reader that has gone: a FIFO's open with no one reading
    fails at once; on Windows the inbox file names a localhost port, and a connection nobody accepts is refused.
    text may be bytes (an Improv packet: tools/board/improv.py)."""
    data = text if isinstance(text, (bytes, bytearray)) else text.encode()
    t0 = time.time()
    while True:
        if WIN or (os.path.isfile(fifo) and _tcp_port(fifo)):
            if not os.path.exists(fifo): raise BoardError('no serial reader (bin/figos-board serial starts it)')
            port = _tcp_port(fifo)
            try:
                if not port: raise OSError('no port in the inbox')
                with socket.create_connection(('127.0.0.1', port), timeout=1.0) as s: s.sendall(_tcp_token(fifo).encode() + b'\n' + data)
                return
            except OSError:
                if time.time() - t0 > timeout: raise BoardError('the serial reader is not running (bin/figos-board serial starts it)')
                time.sleep(0.1)
                continue
        try: fd = os.open(fifo, os.O_WRONLY | os.O_NONBLOCK)
        except FileNotFoundError: raise BoardError('no serial reader (bin/figos-board serial starts it)')
        except OSError:
            if time.time() - t0 > timeout: raise BoardError('the serial reader is not running (bin/figos-board serial starts it)')
            time.sleep(0.1)
            continue
        try: os.write(fd, data)
        finally: os.close(fd)
        return


class Inbox:
    """serial.in, the reader's side (tools/board/serial.py, fake_board.py, the tests' fake reader): what other tools
    send with fifo_write. A FIFO on macOS and Linux; on Windows, which has no FIFOs, a TCP port on 127.0.0.1 that the
    file names (`tcp PORT`). read() never blocks; wait(t) waits up to t s for something to read."""
    def __init__(self, path):
        self.path = path
        if WIN:
            self.ls = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self.ls.bind(('127.0.0.1', 0))
            self.ls.listen(8)
            self.ls.setblocking(False)
            self.conns = []                   # [socket, authenticated, bytes before the token's newline]
            self.token = secrets.token_hex(16)
            tmp = path + '.tmp'
            open(tmp, 'w').write(f'tcp {self.ls.getsockname()[1]} {self.token}\n')
            os.replace(tmp, path)
        else:
            if not os.path.exists(path): os.mkfifo(path)
            self.fd = os.open(path, os.O_RDWR | os.O_NONBLOCK)    # (RDWR: a writer closing never leaves select spinning)
    def fileno(self): return self.fd                              # (macOS, Linux: for select with the serial port)
    def read(self):
        if not WIN:
            try: return os.read(self.fd, 65536)
            except BlockingIOError: return b''
        while True:
            try: c, _ = self.ls.accept()
            except (BlockingIOError, OSError): break
            if len(self.conns) >= 8: c.close(); continue              # (a bound: a tool sends and closes)
            c.setblocking(False); self.conns.append([c, False, b''])
        out = b''
        for e in list(self.conns):
            c = e[0]
            while True:
                try: k = c.recv(65536)
                except (BlockingIOError, InterruptedError): break
                except OSError: k = b''
                if not k: c.close(); self.conns.remove(e); break
                if e[1]: out += k; continue
                e[2] += k
                if b'\n' not in e[2]:
                    if len(e[2]) > 64: c.close(); self.conns.remove(e); break   # no token: dropped
                    continue
                tok, rest = e[2].split(b'\n', 1)
                if not secrets.compare_digest(tok, self.token.encode()): c.close(); self.conns.remove(e); break
                e[1] = True; e[2] = b''; out += rest
        return out
    def wait(self, timeout):
        import select
        rd = [self.ls, *(e[0] for e in self.conns)] if WIN else [self.fd]
        try: select.select(rd, [], [], timeout)
        except (OSError, ValueError): time.sleep(timeout)
    def close(self):
        if WIN:
            for e in self.conns: e[0].close()
            self.ls.close()
            try: os.remove(self.path)
            except OSError: pass
        else: os.close(self.fd)


def log_tail(log, nbytes=1 << 20):
    """The last nbytes of the serial log as text (a log can be hundreds of MB: never read whole)."""
    with open(log, 'rb') as f:
        f.seek(max(0, os.fstat(f.fileno()).st_size - nbytes))
        return f.read().decode('utf-8', 'replace')


def _since(log, mark):
    with open(log, 'rb') as f:
        f.seek(mark)
        return f.read().decode('utf-8', 'replace')


def exchange(d, line, timeout=6.0, want=None):
    """One console command and the reply that is its own. Only what the log gains after the send counts, so old text
    can't answer; and a `get` of a key made up here follows the command, so the console (which handles lines in order)
    marks where the command's own output ends.

    want(reply line) picks the reply; by default the first @OK or @ERR. Returns the reply line. Raises BoardError when
    none comes."""
    if '\n' in line or '\r' in line: raise BoardError('a console line has no line break in it')
    log, fifo = os.path.join(d, 'serial.log'), os.path.join(d, 'serial.in')
    mark = os.path.getsize(log) if os.path.exists(log) else 0
    nonce = 'ack' + secrets.token_hex(4)
    end = f'@OK {nonce} '
    fifo_write(fifo, f'{line}\nget {nonce}\n')
    want = want or (lambda l: l.startswith(('@OK', '@ERR')))
    t0 = time.time()
    while time.time() - t0 < timeout:
        if os.path.exists(log):
            lines = [l.strip() for l in _since(log, mark).splitlines()]
            own = [l for l in lines if want(l) and nonce not in l]
            if own: return own[0]
            if any(l.startswith(end) for l in lines) and timeout - (time.time() - t0) > 1.5:
                timeout = time.time() - t0 + 1.5     # it has answered all it will at once: a reply that comes later is short
        time.sleep(0.05)
    raise BoardError(f'the board did not answer "{line.split(" ", 1)[0]}" in time (is it on? bin/figos-board log shows what it printed)')


def set_setting(d, key, value, timeout=6.0):
    """`set KEY VALUE` on the board. True on its @OK, False on its @ERR; BoardError when it doesn't answer. The value is
    never printed."""
    if ' ' in key or not key: raise BoardError('a setting\'s key has no spaces')
    reply = exchange(d, f'set {key} {value}', timeout, want=lambda l: l == f'@OK set {key}' or l.startswith(f'@ERR set {key}'))
    return reply.startswith('@OK')


if __name__ == '__main__':
    a = sys.argv[1:]
    try:
        if a[:1] == ['ports']:
            print('\n'.join(ports()))
        elif a[:1] == ['pick']:
            print(pick(a[1] if len(a) > 1 else None))
        elif a[:1] == ['check-flash'] and len(a) == 3:
            why = flash_refusal(detected_mb(open(a[2], errors='replace').read()), needed_mb(json.load(open(a[1]))))
            if why: print(why, file=sys.stderr); sys.exit(EXIT_FLASH_SIZE)
        else:
            print(__doc__); sys.exit(1)
    except BoardError as e:
        print(e, file=sys.stderr); sys.exit(e.code)


# ----- one serial reader for the board, whichever tool started it -----

OWNER = os.path.expanduser(os.path.join('~', '.figos', 'serial.owner'))


def owner_dir(default):
    """The board folder whose serial reader is running (figos-board's ~/.figos/board, or another tool's FIGOS_BOARD_DIR), else
    default. Two readers on one port read half each, and a tool talking to the idle one waits for answers that never
    come ("did not answer panel in time"): every tool talks to the one that runs."""
    try:
        d = open(OWNER).read().strip()
        if not pid_file_alive(os.path.join(d, 'serial.pid')): return default
        # two boards on two ports (FIGOS_PORT names one): a reader on another port isn't this board's
        want = os.environ.get('FIGOS_PORT')
        if want and os.path.realpath(d) != os.path.realpath(default):
            try: have = open(os.path.join(d, 'serial.port')).read().strip()
            except OSError: have = ''
            if have.upper() != want.upper(): return default
        return d
    except Exception:
        return default
