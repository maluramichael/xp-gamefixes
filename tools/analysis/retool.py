"""Analyse-Helfer für Exes und Speicherabbilder (tools/dumper), nur Standardbibliothek.

Aufruf (beast, aus dem Repo):  uv run --no-project python -I tools/analysis/retool.py <befehl> ...

Eingabe ist entweder ein Speicherabbild (image.bin aus tools/dumper: Datei-Offset = RVA) oder eine
normale PE-Datei; die wird intern wie vom Windows-Lader in den Speicher gelegt. Adressen sind immer
virtuelle Adressen (Basis aus dem PE-Kopf, bei Abbildern aus sections.txt oder --base).

Befehle:
  find    IMAGE MUSTER...         Trefferzahl und Adressen ("8B 0D ?? ?? ?? ?? 85 C9", "?" = beliebig)
  calls   IMAGE ADRESSE           call/jmp rel32 auf ADRESSE
  xrefs   IMAGE ADRESSE           jede Stelle, an der ADRESSE als 4-Byte-Wert steht (Zeiger, Operanden)
  strings IMAGE TEXT...           TEXT als ASCII und UTF-16
  dis     IMAGE START [ENDE|+N]   Disassembly (objdump aus WinLibs, Intel-Syntax)
  read    IMAGE ADRESSE TYP [N]   Werte lesen: f32 f64 i32 u32 i16 u8
  diff    IMAGE1 IMAGE2           unterschiedliche Bytes im Code-Abschnitt (z. B. zwei Abbilder)
  sections IMAGE                  Abschnitte mit Adressen
  big     DATEI.big               Inhaltsverzeichnis eines SAGE-Archivs (BIGF/BIG4)

Standard: Suche nur im ersten Code-Abschnitt, mit --all im ganzen Abbild.
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile


def parse_pe(data):
    if data[:2] != b'MZ':
        return None
    pe = struct.unpack_from('<I', data, 0x3C)[0]
    if data[pe:pe + 4] != b'PE\0\0':
        return None
    nsec = struct.unpack_from('<H', data, pe + 6)[0]
    optsize = struct.unpack_from('<H', data, pe + 20)[0]
    opt = pe + 24
    base = struct.unpack_from('<I', data, opt + 28)[0]
    size_of_image = struct.unpack_from('<I', data, opt + 56)[0]
    size_of_headers = struct.unpack_from('<I', data, opt + 60)[0]
    entry = struct.unpack_from('<I', data, opt + 16)[0]
    sections = []
    for i in range(nsec):
        s = opt + optsize + i * 40
        name = data[s:s + 8].rstrip(b'\0').decode('latin-1')
        vsize, va, rawsize, rawptr = struct.unpack_from('<IIII', data, s + 8)
        chars = struct.unpack_from('<I', data, s + 36)[0]
        sections.append(dict(name=name, va=va, vsize=vsize, rawptr=rawptr, rawsize=rawsize, chars=chars))
    return dict(base=base, size=size_of_image, headers=size_of_headers, entry=entry, sections=sections)


def load(path, base_override=None):
    data = open(path, 'rb').read()
    pe = parse_pe(data)
    if pe is None:
        base = base_override if base_override is not None else 0x400000
        return bytes(data), base, None
    if len(data) == pe['size']:
        image = data  # schon Speicherlayout (Abbild aus tools/dumper)
    else:
        buf = bytearray(pe['size'])
        buf[:pe['headers']] = data[:pe['headers']]
        for s in pe['sections']:
            chunk = data[s['rawptr']:s['rawptr'] + min(s['rawsize'], s['vsize'] or s['rawsize'])]
            buf[s['va']:s['va'] + len(chunk)] = chunk
        image = bytes(buf)
    base = pe['base']
    # Abbilder unter Windows 10+ tragen die echte Ladeadresse im Kopf; sections.txt daneben ist maßgeblich
    side = os.path.join(os.path.dirname(os.path.abspath(path)), 'sections.txt')
    if os.path.exists(side):
        m = re.search(r'image_base=([0-9A-Fa-f]+)', open(side, encoding='utf-8-sig').read())
        if m:
            base = int(m.group(1), 16)
    if base_override is not None:
        base = base_override
    return image, base, pe


def code_range(pe, image):
    if pe:
        for s in pe['sections']:
            if s['chars'] & 0x20:
                return s['va'], s['va'] + (s['vsize'] or s['rawsize'])
    return 0, len(image)


def pattern_regex(text):
    parts = []
    for tok in text.split():
        if tok.startswith('?'):
            parts.append(b'.')
        else:
            parts.append(re.escape(bytes([int(tok, 16)])))
    return re.compile(b''.join(parts), re.S)


def num(s):
    return int(s, 0) if s.lower().startswith('0x') else int(s, 16)


def cmd_find(a):
    image, base, pe = load(a.image, a.base)
    lo, hi = (0, len(image)) if a.all else code_range(pe, image)
    for p in a.patterns:
        hits = [m.start() for m in pattern_regex(p).finditer(image, lo, hi)]
        shown = ' '.join(hex(base + h) for h in hits[:a.limit])
        print(f'{len(hits):5}  {p}\n       {shown}{" ..." if len(hits) > a.limit else ""}')


def cmd_calls(a):
    image, base, pe = load(a.image, a.base)
    target = num(a.address) - base
    lo, hi = code_range(pe, image)
    for i in range(lo, hi - 5):
        op = image[i]
        if op in (0xE8, 0xE9) and i + 5 + struct.unpack_from('<i', image, i + 1)[0] == target:
            print(hex(base + i), 'call' if op == 0xE8 else 'jmp', image[max(lo, i - 12):i + 5].hex(' '))


def cmd_xrefs(a):
    image, base, pe = load(a.image, a.base)
    needle = struct.pack('<I', num(a.address))
    lo, hi = (0, len(image)) if a.all else code_range(pe, image)
    i = image.find(needle, lo, hi)
    while i != -1:
        print(hex(base + i), image[max(0, i - 6):i + 8].hex(' '))
        i = image.find(needle, i + 1, hi)


def cmd_strings(a):
    image, base, _ = load(a.image, a.base)
    for t in a.texts:
        for enc in ('ascii', 'utf-16-le'):
            p = t.encode(enc)
            hits, i = [], image.find(p)
            while i != -1 and len(hits) < 20:
                hits.append(hex(base + i))
                i = image.find(p, i + 1)
            print(f'{t!r} {enc}: {" ".join(hits) or "-"}')


def cmd_dis(a):
    image, base, _ = load(a.image, a.base)
    start = num(a.start)
    end = start + 0x80 if a.end is None else (start + num(a.end[1:]) if a.end.startswith('+') else num(a.end))
    objdump = shutil.which('objdump')
    if not objdump:
        sys.exit('objdump fehlt (WinLibs: winget install BrechtSanders.WinLibs.POSIX.UCRT)')
    with tempfile.TemporaryDirectory() as tmp:
        f = os.path.join(tmp, 'slice.bin')
        open(f, 'wb').write(image[start - base:end - base])
        out = subprocess.run([objdump, '-D', '-b', 'binary', '-m', 'i386', '-M', 'intel',
                              f'--adjust-vma={hex(start)}', f], capture_output=True, text=True).stdout
    print('\n'.join(out.splitlines()[7:]))


def cmd_read(a):
    image, base, _ = load(a.image, a.base)
    fmt = {'f32': '<f', 'f64': '<d', 'i32': '<i', 'u32': '<I', 'i16': '<h', 'u8': '<B'}[a.type]
    size = struct.calcsize(fmt)
    addr = num(a.address)
    for k in range(a.count):
        print(hex(addr + k * size), struct.unpack_from(fmt, image, addr - base + k * size)[0])


def cmd_diff(a):
    i1, base, pe = load(a.image1)
    i2, _, _ = load(a.image2)
    lo, hi = code_range(pe, i1)
    run = None
    for i in range(lo, min(hi, len(i2))):
        if i1[i] != i2[i]:
            run = run or i
        elif run is not None:
            print(hex(base + run), i - run, i1[run:i].hex(' '), '->', i2[run:i].hex(' '))
            run = None


def cmd_sections(a):
    image, base, pe = load(a.image, a.base)
    if not pe:
        sys.exit('kein PE-Kopf')
    print(f'Basis {hex(base)}, SizeOfImage {hex(pe["size"])}, Einstieg {hex(base + pe["entry"])}')
    for s in pe['sections']:
        print(f'{s["name"]:8} {hex(base + s["va"]):>10} vsize {hex(s["vsize"]):>9} raw {hex(s["rawsize"]):>9} '
              f'chars {s["chars"]:08X}')


def cmd_big(a):
    data = open(a.file, 'rb').read()
    magic = data[:4]
    if magic not in (b'BIGF', b'BIG4'):
        sys.exit(f'kein BIG-Archiv ({magic!r})')
    count = struct.unpack_from('>I', data, 8)[0]
    pos = 16
    total = 0
    for _ in range(count):
        offset, size = struct.unpack_from('>II', data, pos)
        end = data.index(b'\0', pos + 8)
        name = data[pos + 8:end].decode('latin-1')
        pos = end + 1
        total += size
        print(f'{size:10}  {name}')
    print(f'{count} Dateien, {total} Bytes')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--base', type=num, help='Ladeadresse erzwingen (hex)')
    ap.add_argument('--all', action='store_true', help='ganzes Abbild statt nur Code-Abschnitt')
    sub = ap.add_subparsers(dest='cmd', required=True)
    p = sub.add_parser('find'); p.add_argument('image'); p.add_argument('patterns', nargs='+'); p.add_argument('--limit', type=int, default=8)
    p = sub.add_parser('calls'); p.add_argument('image'); p.add_argument('address')
    p = sub.add_parser('xrefs'); p.add_argument('image'); p.add_argument('address')
    p = sub.add_parser('strings'); p.add_argument('image'); p.add_argument('texts', nargs='+')
    p = sub.add_parser('dis'); p.add_argument('image'); p.add_argument('start'); p.add_argument('end', nargs='?')
    p = sub.add_parser('read'); p.add_argument('image'); p.add_argument('address'); p.add_argument('type'); p.add_argument('count', nargs='?', type=int, default=1)
    p = sub.add_parser('diff'); p.add_argument('image1'); p.add_argument('image2')
    p = sub.add_parser('sections'); p.add_argument('image')
    p = sub.add_parser('big'); p.add_argument('file')
    a = ap.parse_args()
    globals()['cmd_' + a.cmd](a)


if __name__ == '__main__':
    main()
