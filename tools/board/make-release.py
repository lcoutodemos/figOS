#!/usr/bin/env python3
"""A release folder from an ESP-IDF build: what a GitHub Release would carry (none is published yet), what the web
flasher (web/) reads, and what the CLI fallback in web/README.md flashes.

  tools/board/make-release.py [--build build] [--out dist] [--merged PATH] [--tag v0.1.0] [--board ID]

The folder dist/figos-VERSION-BOARD/ has the partition images, the merged image (idf.py merge-bin, for an empty board only: it
covers the settings partition), flash_args, manifest.json (offsets, sizes, hashes, the partition table),
NOTICES.txt and SHA256SUMS; the ELF and map go beside it, in figos-VERSION-BOARD-debug/ (they name the build machine's paths). --tag: fails unless it's v + core/fig_version.h's version. --board: the device profile the
build is for (tools/figos/profiles/ID.json; the Waveshare 1.75C by default), named in manifest.json."""
import argparse, glob, hashlib, json, os, re, shutil, struct, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BOARD = 'waveshare-amoled-1.75c'
# what an update must leave alone: all of it except the firmware slots and the boot data
REPLACED_ON_UPDATE = {'otadata', 'ota_0', 'ota_1'}
LICENCES = ['components/figos/assets/fonts/OFL.txt', 'components/figos/assets/fonts/TRADEMARKS.md', 'components/figos/assets/MonaSans-OFL.txt',
            'components/figos/assets/MonaspaceNeon-OFL.txt', 'components/figos/ui/APACHE-2.0.txt', 'tools/host/third_party/cJSON/LICENSE',
            'NOTICE', 'components/figos/third_party/qrcodegen/LICENSE.txt', 'components/figos/third_party/monocypher/LICENCE.md',
            'components/wamr/wamr/LICENSE', 'components/figos/third_party/bmi270/LICENSE']
TYPES = {0: 'app', 1: 'data'}


def sha256(b): return hashlib.sha256(b).hexdigest()


def fig_version():
    t = open(os.path.join(ROOT, 'components/figos/core/fig_version.h')).read()
    return re.search(r'#define FIG_OS_VERSION "([^"]+)"', t).group(1)


def parse_table(b):
    out = []
    for i in range(0, len(b) - 31, 32):
        e = b[i:i + 32]
        if e[:2] != b'\xaa\x50': break
        off, size = struct.unpack('<II', e[4:12])
        out.append({'label': e[12:28].rstrip(b'\0').decode(), 'type': e[2], 'subtype': e[3], 'offset': off, 'size': size})
    return out


def padded_md5(b):
    """The MD5 the ROM loader's stub reports after a write: esptool pads an image to 4 bytes with 0xFF."""
    return hashlib.md5(b + b'\xff' * (-len(b) % 4)).hexdigest()


def image(name, path, data, offset):
    return {'name': name, 'path': path, 'offset': offset, 'size': len(data), 'sha256': sha256(data), 'md5': padded_md5(data),
            'padded_size': len(data) + (-len(data) % 4)}


def notices():
    head = ['figOS binary notices', '', 'This firmware contains the third-party software below. Licences not in the figOS',
            'repository are copied here from the components the build used.', '']
    readme = open(os.path.join(ROOT, 'README.md')).read()
    m = re.search(r'^## (?:Licence and c|C)redits\n(.*?)(?=^## |\Z)', readme, re.S | re.M)
    parts = ['\n'.join(head), m.group(1).strip() if m else '']
    for rel in LICENCES:
        parts.append(f'----- {rel} -----\n' + open(os.path.join(ROOT, rel), errors='replace').read())
    for d in sorted(glob.glob(os.path.join(ROOT, 'managed_components', '*'))):
        for f in sorted(glob.glob(os.path.join(d, '*'))):
            if re.match(r'(LICEN[CS]E|COPYING|NOTICE)', os.path.basename(f), re.I) and os.path.isfile(f):
                parts.append(f'----- {os.path.basename(d)}: {os.path.basename(f)} -----\n' + open(f, errors='replace').read())
    idf = os.environ.get('IDF_PATH')
    if idf and os.path.exists(os.path.join(idf, 'COPYRIGHT.rst')):
        parts.append('----- ESP-IDF: COPYRIGHT.rst -----\n' + open(os.path.join(idf, 'COPYRIGHT.rst'), errors='replace').read())
    return '\n\n'.join(parts) + '\n'


def make(build, out, merged, tag=None, board=BOARD):
    version = fig_version()
    if tag and tag != f'v{version}': sys.exit(f'the tag {tag} is not v{version} (components/figos/core/fig_version.h)')
    fa = json.load(open(os.path.join(build, 'flasher_args.json')))
    desc = json.load(open(os.path.join(build, 'project_description.json')))
    # The two 16 MB targets share a layout. Check build identity before naming the release.
    marker = os.path.join(build, 'figos-board.txt')
    if os.path.exists(marker):
        if open(marker).read().strip() != board: sys.exit('the selected board does not match the firmware build')
    elif board == 'm5stack-stopwatch':
        sys.exit('missing figos-board.txt: rebuild for m5stack-stopwatch')
    prof = json.load(open(os.path.join(ROOT, f'tools/figos/profiles/{board}.json')))
    fs = fa['flash_settings']
    if not prof.get('supported') or fs.get('flash_size') != f"{prof['soc']['flash_mb']}MB":
        sys.exit('the selected board does not match the firmware flash size')
    pv = desc.get('project_version', '')
    commit = pv.split('+', 1)[1] if '+' in pv else 'unknown'
    if tag and commit.endswith('-dirty'): sys.exit(f'a release is built from a clean checkout; this build is {pv}')
    # one folder per board, so the boards' releases sit side by side; the inputs are checked before it is replaced
    dest = os.path.join(out, f'figos-{version}-{board}')
    if not os.path.isfile(merged): sys.exit(f'{merged} is missing: run idf.py merge-bin first')
    # A previous merge can have the same partition layout and target a different board.
    mdata = open(merged, 'rb').read()
    app = open(os.path.join(build, fa['app']['file']), 'rb').read()
    offset = int(fa['app']['offset'], 16)
    if mdata[offset:offset + len(app)] != app: sys.exit('stale merged application: run idf.py merge-bin again')
    shutil.rmtree(dest, ignore_errors=True)
    os.makedirs(dest)
    names = {v['file']: k for k, v in fa.items() if isinstance(v, dict) and 'file' in v}
    images, table = [], None
    for off, f in sorted(fa['flash_files'].items(), key=lambda kv: int(kv[0], 16)):
        data = open(os.path.join(build, f), 'rb').read()
        base = os.path.basename(f)
        # every image is a file of its own in the folder: two build files with one name would leave one of them
        if any(i['path'] == base for i in images): sys.exit(f'two images are named {base}')
        name = {'app': 'firmware', 'otadata': 'otadata', 'partition-table': 'partition-table', 'bootloader': 'bootloader'}.get(names.get(f, ''), os.path.splitext(base)[0])
        shutil.copyfile(os.path.join(build, f), os.path.join(dest, base))
        images.append(image(name, base, data, int(off, 16)))
        if base == 'partition-table.bin': table = parse_table(data)
    if not table: sys.exit('the build has no partition table')
    # the updater's promise, checked here: no image lands in a partition an update must keep
    kept = [p for p in table if p['label'] not in REPLACED_ON_UPDATE]
    for im in images:
        for p in kept:
            if im['offset'] < p['offset'] + p['size'] and p['offset'] < im['offset'] + im['size']:
                sys.exit(f'{im["name"]} overlaps {p["label"]}, which an update keeps')
    mname = f'figos-{version}-{board}-merged.bin'
    shutil.copyfile(merged, os.path.join(dest, mname))
    args = ' '.join(fa.get('write_flash_args', []))
    open(os.path.join(dest, 'flash_args'), 'w').write(args + '\n' + ''.join(f'{i["offset"]:#x} {i["path"]}\n' for i in images))
    debug = []
    elf = os.path.join(build, fa.get('app', {}).get('file', '').replace('.bin', '.elf'))
    # the ELF and map (to decode a crash's addresses) carry the build machine's paths: kept beside the release, not in it
    ddest = dest.rstrip('/') + '-debug'
    os.makedirs(ddest, exist_ok=True)
    for src in (elf, elf[:-4] + '.map'):
        shutil.copyfile(src, os.path.join(ddest, os.path.basename(src)))
        debug.append({'path': os.path.basename(src), 'sha256': sha256(open(src, 'rb').read())})
    open(os.path.join(dest, 'NOTICES.txt'), 'w').write(notices())
    manifest = {
        'schema': 1, 'product': 'figOS', 'version': version, 'commit': commit, 'idf': desc.get('git_revision', ''),
        'board': {'id': board, 'name': prof['name'], 'chip': 'ESP32-S3', 'flash_mb': prof['soc']['flash_mb']},
        'improv': True,                  # the firmware answers Improv on its USB console (core/improv.c)
        'flash': fs, 'images': images,
        'merged': {'path': mname, 'offset': 0, 'size': len(mdata), 'sha256': sha256(mdata)},
        'partitions': [{**p, 'type': TYPES.get(p['type'], p['type'])} for p in table],
        'kept_on_update': [p['label'] for p in kept], 'debug': debug, 'notices': 'NOTICES.txt',
    }
    json.dump(manifest, open(os.path.join(dest, 'manifest.json'), 'w'), indent=1)
    sums = sorted(f for f in os.listdir(dest))
    open(os.path.join(dest, 'SHA256SUMS'), 'w').write(''.join(f'{sha256(open(os.path.join(dest, f), "rb").read())}  {f}\n' for f in sums))
    return dest


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--build', default='build')
    ap.add_argument('--out', default='dist')
    ap.add_argument('--merged')
    ap.add_argument('--tag')
    ap.add_argument('--board', default=BOARD)
    a = ap.parse_args()
    print(make(a.build, a.out, a.merged or os.path.join(a.build, 'merged-binary.bin'), a.tag, a.board))
