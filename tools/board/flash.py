#!/usr/bin/env python3
"""Build and flash an ESP-IDF project (figOS by default; FIGOS_PROJECT or the first argument: another project's firmware
folder), with the serial reader (tools/board/serial.py) stopped while the flasher owns the port and started again
after. ESP-IDF 5.5.2 in ~/esp/esp-idf (IDF_PATH to override): its export.sh on macOS and Linux, export.ps1 on Windows.
FIGOS_IDF_BUILD_DIR: the build folder (idf.py -B), e.g. one of its own for a build against another figOS checkout
(a product built on figOS, building against a local checkout). FIGOS_PORT: the board's port (with several boards on USB it has to be named).

A board with no figOS partition table yet (the first flash: its factory firmware is overwritten) is flashed only after
the chip, its flash size, the board it is flashed as and what is overwritten are printed and `yes` is typed;
FIGOS_YES=1 (figos-board flash --yes) answers for you. It never overrides a conflicting installed model.

Exits 0 when the board has the firmware; 1 on a build or flash failure; 2 several boards, 3 no board, 4 incompatible board,
5 a first flash not confirmed.
FIGOS_NO_READER=1 (tools/board/test_tools.py): the serial reader is left alone, neither stopped nor started.

  tools/board/flash.py [PROJECT]          (bin/figos-board flash runs it; tools/board/flash.sh is the same)
"""
import hashlib, importlib.util, json, os, re, shutil, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location('figos_boards', os.path.join(HERE, 'boards.py'))
boards = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(boards)

PROJECT = os.path.abspath((sys.argv[1] if len(sys.argv) > 1 else None) or os.environ.get('FIGOS_PROJECT') or os.path.join(HERE, '..', '..'))
D = os.path.expanduser(os.environ.get('FIGOS_BOARD_DIR') or os.path.join('~', '.figos', 'board'))
os.makedirs(D, exist_ok=True)
PY = os.environ.get('FIGOS_PY') or boards.idf_python() or sys.executable
NO_READER = bool(os.environ.get('FIGOS_NO_READER'))
PORT = None


def reader_stop():
    if NO_READER: return
    pid = os.path.join(D, 'serial.pid')
    try: on = open(os.path.join(D, 'serial.port')).read().strip()
    except OSError: on = ''
    if boards.pid_file_alive(pid) and (not PORT or not on or on == PORT):
        boards.pid_stop(open(pid).read().strip())
        time.sleep(0.5)
    # every reader on this board's port, not just the one in the pid file; another board's, on another port, keeps
    # running (two boards on one Mac)
    if boards.stop_readers(PORT): time.sleep(0.5)


def reader_start():
    if NO_READER: return
    boards.spawn_detached([PY, os.path.join(HERE, 'serial.py')],
                          env={**os.environ, 'FIGOS_PORT': PORT or os.environ.get('FIGOS_PORT', ''), 'FIGOS_BOARD_DIR': D})


def leave(code, msg=None):
    if msg: print(msg, flush=True)
    reader_start()
    sys.exit(code)


def find_port():
    """The port: True with PORT set; False while there's none (the caller waits); several boards stop everything."""
    global PORT
    try:
        PORT = boards.pick()
        return True
    except boards.BoardError as e:
        if e.code == boards.EXIT_SEVERAL: print(e, file=sys.stderr); sys.exit(boards.EXIT_SEVERAL)
        PORT = None
        return False


def log_to(name, r):
    open(os.path.join(D, name), 'w', encoding='utf-8', errors='replace').write((r.stdout or '') + (r.stderr or ''))
    return (r.stdout or '') + (r.stderr or '')


def flash_parts(B):
    """What write_flash @flash_args writes: [(offset, file)] from the build's flash_args."""
    try: lines = open(os.path.join(B, 'flash_args'), encoding='utf-8').read().split()
    except OSError: return []
    return [(lines[i], lines[i + 1]) for i in range(len(lines) - 1) if re.fullmatch(r'0x[0-9a-fA-F]+', lines[i])]


def check_install(esptool, env, B, fid, board, need):
    """Check the installed model in the loader, or ask before overwriting factory firmware."""
    def read(offset, size):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, 'read.bin')
            r = subprocess.run(esptool + ['-p', PORT, '-b', '921600', '--before', 'no_reset', '--after', 'no_reset',
                                          'read_flash', hex(offset), hex(size), path], env=env, capture_output=True, text=True, errors='replace')
            log_to('read-table.log' if offset == 0x8000 else 'read-model.log', r)
            try: data = open(path, 'rb').read() if r.returncode == 0 else b''
            except OSError: return None
            return data if len(data) == size else None

    table = read(0x8000, 0xc00)
    offsets = boards.table_offsets(table or b'')
    if board and len(boards.boards_for_mb(need)) > 1:
        if table is None: return 'Could not read the partition table. Nothing was written.'
        if 'figstore' in offsets and 'ota_0' in offsets:
            return boards.installed_refusal(board, offsets['ota_0'], read)
    if 'figstore' in offsets: return
    mb = boards.detected_mb(fid)
    bid = board or boards.DEFAULT_BOARD
    print('\nThis board has no figOS partition table yet' if table is not None else
          '\nThe board\'s partition table couldn\'t be read, so this may be its first figOS flash', flush=True)
    chip = boards.detected_chip(fid) or 'ESP32-S3 (esptool didn\'t name it)'
    size = f'{mb:g} MB' if mb else 'size not read'
    print(f'  chip        {chip}')
    print(f'  flash       {size}')
    print(f'  flashes as  {boards.board_name(bid)} ({bid})')
    parts = flash_parts(B)
    print('  overwrites  the firmware the board runs now (its factory firmware on a new board): '
          + ', '.join(f'{os.path.basename(f)} at {o}' for o, f in parts))
    print('To keep the factory firmware, stop here and copy the whole flash first (from ESP-IDF\'s environment):')
    print(f'  esptool.py --chip esp32s3 -p {PORT} read_flash 0 ALL backup.bin', flush=True)
    if os.environ.get('FIGOS_YES') == '1': print('FIGOS_YES=1: flashing', flush=True); return
    answer = ''
    if sys.stdin and sys.stdin.isatty():
        try: answer = input('Type yes to flash figOS: ').strip().lower()
        except EOFError: answer = ''
    else:
        print('No terminal to ask in: run again with --yes (FIGOS_YES=1) to flash this board', flush=True)
    if answer != 'yes':
        subprocess.run(esptool + ['-p', PORT, '--before', 'no_reset', '--after', 'hard_reset', 'read_mac'], env=env, capture_output=True)
        leave(boards.EXIT_UNCONFIRMED, 'Not flashed: nothing was written')


def main():
    find_port()
    reader_stop()
    try: env = boards.idf_env()
    except boards.BoardError as e: leave(1, str(e))
    env = {**env, 'FIGOS_BOARD_DIR': D}
    idf_py = boards.which('idf.py', env)
    py = boards.which('python', env) or PY
    if not idf_py: leave(1, 'ESP-IDF\'s environment has no idf.py: bin/figos doctor says what\'s wrong')
    esptool = [py, '-m', 'esptool', '--chip', 'esp32s3']
    # The board: FIGOS_BOARD (figos-board --board), else the one on USB, told apart by its flash chip (the 1.75C's 32 MB,
    # two 16 MB boards need an explicit choice), read once here and restarted; a project without boards builds its own
    board = os.environ.get('FIGOS_BOARD')
    if board and board not in boards.supported_boards():
        leave(1, f'FIGOS_BOARD {board}: no such board ({", ".join(boards.supported_boards())})')
    multi = boards.project_has_boards(PROJECT)
    if multi and not board and PORT:
        r = subprocess.run(esptool + ['-p', PORT, '-b', '921600', '--before', 'default_reset', '--after', 'hard_reset',
                                      '--connect-attempts', '3', 'flash_id'], env=env, capture_output=True, text=True, errors='replace')
        mb = boards.detected_mb(log_to('flash-id.log', r)) if r.returncode == 0 else None
        board = boards.board_for_mb(mb)
        if board: print(f'the board: {boards.board_name(board)} ({mb:g} MB of flash)', flush=True)
        elif boards.boards_for_mb(mb):
            choices = ' or '.join('--board ' + b for b in boards.boards_for_mb(mb))
            leave(boards.EXIT_FLASH_SIZE, f'{mb:g} MB matches several boards. Choose {choices}. Nothing was written.')
        elif mb: leave(1, f'a board with {mb:g} MB of flash is none figOS supports: --board ID names one ({", ".join(boards.supported_boards())})')
        else: leave(1, 'cannot identify the flash size. Select --board ID explicitly. Nothing was written.')
    if board: env['FIGOS_BOARD'] = board
    # FIGOS_IDF_BUILD_DIR: absolute, or relative to the project (idf.py runs there), made absolute once for every use
    # below; else each board its own (build, build-crowpanel, build-m5stack-stopwatch)
    bdir = os.environ.get('FIGOS_IDF_BUILD_DIR')
    if not bdir and board and board != boards.DEFAULT_BOARD: bdir = os.path.basename(boards.board_build_dir(PROJECT, board))
    B = os.path.join(PROJECT, bdir) if bdir else os.path.join(PROJECT, 'build')
    # (idf.py is a script on macOS and Linux, idf.py.exe on Windows; a .py found on its own runs with ESP-IDF's Python)
    cmd = ([py, idf_py] if idf_py.lower().endswith('.py') and boards.WIN else [idf_py]) + (['-B', B] if bdir else []) + ['build']
    r = subprocess.run(cmd, cwd=PROJECT, env=env, capture_output=True, text=True, errors='replace')
    out = log_to('build.log', r)
    for l in out.splitlines():
        if re.search(r' error|error:|FAILED|fatal|Project build complete', l): print(l)
    if r.returncode or not os.path.isfile(os.path.join(B, 'flash_args')):
        leave(1, 'the build failed: nothing flashed (an older build is never written)')
    why = boards.build_refusal(B, board)
    if why: leave(1, why)
    # Flashed through the USB-JTAG unit's own reset first (--before usb_reset: it reaches a board whose firmware crashes
    # or loops at boot, with no button held), then the classic DTR/RTS reset, a few rounds each: download mode by hand is
    # the last resort, not the way (design/os/foundation.md, "Recovering a board over USB"). The chip's size is read
    # first, in the same loader session: a board too small for the build's partitions is refused before anything is
    # written.
    # the approval belongs to one chip (its MAC): a different board on the port is checked and asked about again, and a
    # write needs this attempt's own successful read
    ok = False
    confirmed_mac = None
    for rnd in range(1, 5):
        for before in ('default_reset', 'usb_reset'):
            for _ in range(20):                    # (a reset re-enumerates the USB device: up to 20 s for its port)
                if find_port(): break
                time.sleep(1)
            if not PORT: print('  flash: no USB port (the board is off or unplugged?)'); continue
            r = subprocess.run(esptool + ['-p', PORT, '-b', '921600', '--before', before, '--after', 'no_reset',
                                          '--connect-attempts', '3', 'flash_id'], env=env, capture_output=True, text=True, errors='replace')
            fid = log_to('flash-id.log', r)
            if r.returncode != 0:
                # nothing is written without this attempt's size check
                print(f'  flash: the chip couldn\'t be read with --before {before} (round {rnd}); trying again')
                continue
            have = boards.detected_mb(fid)
            need = boards.needed_mb(json.load(open(os.path.join(B, 'flasher_args.json'))))
            why = boards.flash_refusal(have, need)
            if not why and multi and not board and len(boards.boards_for_mb(have)) > 1:
                why = 'Several boards share this flash size. Select --board ID explicitly. Nothing was written.'
            m = re.search(r'MAC:\s*([0-9a-f:]{17})', fid, re.I)
            mac = m.group(1).lower() if m else None
            if not why and (mac is None or mac != confirmed_mac):
                if confirmed_mac is not None: print('  flash: another board is on the port now: checking it again')
                why = check_install(esptool, env, B, fid, board, need)
                confirmed_mac = mac
                if mac is None: confirmed_mac = object()   # (no MAC printed: asked again on every attempt)
            if why:
                print(why, file=sys.stderr)
                subprocess.run(esptool + ['-p', PORT, '--before', 'no_reset', '--after', 'hard_reset', 'read_mac'], env=env, capture_output=True)
                leave(boards.EXIT_FLASH_SIZE)
            r = subprocess.run(esptool + ['-p', PORT, '-b', '921600', '--before', before, '--after', 'hard_reset',
                                          '--connect-attempts', '3', 'write_flash', '@flash_args'], cwd=B, env=env,
                               capture_output=True, text=True, errors='replace')
            log_to('flash.log', r)
            if r.returncode == 0: ok = True; break
            print(f'  flash: no answer with --before {before} (round {rnd}); trying again')
        if ok: break
        # (the serial channel can be dead while the firmware runs: a USB reset from the Mac brings it back)
        if sys.platform == 'darwin' and shutil.which('clang'):
            exe = os.path.join(D, 'usb-reenumerate')
            if subprocess.run(['clang', '-framework', 'IOKit', '-framework', 'CoreFoundation', os.path.join(HERE, 'usb-reenumerate.c'),
                               '-o', exe], capture_output=True).returncode == 0:
                if subprocess.run([exe], capture_output=True).returncode == 0: time.sleep(2)
    if not ok:
        try: print('\n'.join(open(os.path.join(D, 'flash.log'), errors='replace').read().splitlines()[-5:]))
        except OSError: pass
        leave(1, 'FAILED: the board didn\'t answer over USB (unplug it and its battery, plug in again, run this again)')
    print('Done (flashed; the board restarts)', flush=True)
    # the ELF just flashed, kept by its SHA-256 (what a core dump names): figos-board coredump decodes with it
    elfs = sorted(f for f in os.listdir(B) if f.endswith('.elf'))
    if elfs:
        elf = os.path.join(B, elfs[0])
        h = hashlib.sha256(open(elf, 'rb').read()).hexdigest()
        os.makedirs(os.path.join(D, 'elf'), exist_ok=True)
        dst = os.path.join(D, 'elf', f'{h}.elf')
        if not os.path.exists(dst): shutil.copyfile(elf, dst)
    reader_start()


if __name__ == '__main__':
    main()
