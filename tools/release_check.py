#!/usr/bin/env python3
"""Run before publishing. Exit 0 = nothing found.   tools/release_check.py
Looks at every file that would ship (and dist/, windows/ output) for firmware, Kenwood updaters, private paths, addresses and
e-mail addresses, and - if D72_IMAGES points at a folder with YOUR decoded TH-D72 images (*.bin) - for any 16-byte run that also
occurs in them, also inside base64 blobs (the engine in the page). Private words, one per line, can be listed in a file named by
$RELEASE_CHECK_PRIVATE (call signs, names, host names). Our own code, modelled on the TS-2000 emulator's check."""
import base64, os, pathlib, re, sys, zlib
R = pathlib.Path(__file__).resolve().parent.parent; bad = []
SKIP = {'local', 'firmware', '.git', '__pycache__', 'node_modules', 'build'}; BUILD = {'engine/d72emu', 'engine/engine.wasm'}
files = [p for p in R.rglob('*') if p.is_file() and not SKIP & set(p.relative_to(R).parts) and str(p.relative_to(R)) not in BUILD]
TEXT = [(r'(?<![\d.])(10|192\.168|172\.(1[6-9]|2\d|3[01]))\.\d{1,3}\.\d{1,3}(\.\d{1,3})?(?![\d.])', 'private address'),
        ('/work' + r'space\b', 'host path'), ('/ho' + 'me/[a-z]', 'home path'), (r'[\w.+-]+@[\w-]+\.(com|net|org)', 'e-mail address'),
        (r'\b[A-Z]{1,2}\d[A-Z]{1,3}\b(?<!N0CALL)(?<!N0TEST)', 'call-sign-like word')]
ALLOW_CALL = {'N0CALL', 'N0TEST', 'TH', 'D72', 'M16C', 'M32C', 'R8C', 'NC30', 'U2', 'U5', 'U7', 'P1', 'A0', 'A1', 'R0', 'R1', 'R2', 'R3', 'FB', 'SB'}
pf = os.environ.get('RELEASE_CHECK_PRIVATE'); TEXT += [(re.escape(w), 'private word') for w in (pathlib.Path(pf).read_text().split('\n') if pf else []) if w.strip()]
def counting(r):          # generic tables every program has (0123456789ABCDEF, 0a 0b 0c ...): a run of 11+ equal steps
    best = run = 0
    for k in range(len(r) - 2):
        run = run + 1 if (r[k + 2] - r[k + 1]) & 255 == (r[k + 1] - r[k]) & 255 else 0; best = max(best, run)
    return best >= 10 or set(r) <= set(b'0123456789ABCDEFabcdef\x00 ')   # or hex-digit text
N = 16; sh = set(); imgs = list(pathlib.Path(os.environ.get('D72_IMAGES', '/nonexistent')).glob('*.bin'))
for f in imgs:
    b = f.read_bytes(); sh.update(b[i:i + N] for i in range(0, len(b) - N) if len(set(b[i:i + N])) > 7 and not counting(b[i:i + N]))
# the updater's scrambled hex text and the PE/.NET markers of a Kenwood updater
UPD = [rb'(?:[0-9A-F]{8,}\r?\n){50,}', rb'MZ\x90\x00']
for p in files:
    b = p.read_bytes(); n = str(p.relative_to(R)); parts = [b]
    if p.suffix.lower() in {'.bin', '.exe', '.zip', '.cab', '.chm', '.pdf', '.dat', '.hex', '.ee', '.sflash'} and not n.startswith('dist/'): bad.append((n, 'firmware-like file'))
    if len(b) > 1 << 20: bad.append((n, 'larger than 1 MB'))
    for rx in UPD:
        if re.search(rx, b) and not n.endswith('.exe'): bad.append((n, 'updater-like content: ' + rx.decode('latin1')[:20]))
    t = b.decode('latin1')
    if n == 'NOTICE': t = '\n'.join(l for l in t.split('\n') if not l.startswith('Copyright'))   # the copyright holder is meant to be there
    for rx, w in TEXT:
        for m in re.finditer(rx, t, re.I if w == 'private word' else 0):
            if w == 'call-sign-like word' and (m[0] in ALLOW_CALL or p.suffix not in {'.md', '.html', '.js', '.txt', '.py', '.cjs'} or not re.search(r'\d', m[0][2:] if len(m[0]) > 3 else m[0])): continue
            if w == 'call-sign-like word': continue          # reported only through RELEASE_CHECK_PRIVATE (too many false hits)
            bad.append((n, f'{w}: {m[0][:40]}')); break
    for m in re.finditer(rb'[A-Za-z0-9+/]{4000,}={0,2}', b): parts.append(base64.b64decode(m[0] + b'=' * (-len(m[0]) % 4)))
    if sh:
        for q in parts:
            for i in range(len(q) - N):
                if q[i:i + N] in sh: bad.append((n, f'16 bytes also in a firmware image, at {i:#x}: {q[i:i + N].hex()}')); break
if not imgs: bad.append(('D72_IMAGES', 'not set or empty: nothing was compared with real firmware'))
for n, w in bad: print('FOUND', n, '-', w)
print(len(files), 'files checked against', len(imgs), 'firmware images:', f'{len(bad)} findings' if bad else 'clean'); sys.exit(bool(bad))
