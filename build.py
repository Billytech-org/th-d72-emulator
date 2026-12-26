#!/usr/bin/env python3
"""Pack everything into one HTML file that works offline: dist/th-d72-emulator.html   (run `make -C engine wasm` first)"""
import base64, hashlib, pathlib
R = pathlib.Path(__file__).resolve().parent; V = (R / 'VERSION').read_text().strip(); r = lambda f: (R / 'web' / f).read_text()
wasm = base64.b64encode((R / 'engine/engine.wasm').read_bytes()).decode()
worker = r('worker.js').replace('/*WASI*/', r('wasi.js')).replace('/*SIGNALS*/', r('signals.js'))
worker = f"const D72_WASM='{wasm}';\n" + worker
h = r('index.html')
for k, v in dict(STYLE=r('style.css'), WORKER=worker, FIRMWARE=r('firmware.js'), FACE=r('face.js'), APP=r('app.js')).items():
    assert '</script' not in v.lower(), k; assert h.count(f'/*{k}*/') == 1, k; h = h.replace(f'/*{k}*/', v)
h = h.replace('__VERSION__', V)
(R / 'dist').mkdir(exist_ok=True); o = R / 'dist/th-d72-emulator.html'; o.write_text(h)
print(o.name, len(h) // 1024, 'KB', hashlib.sha256(h.encode()).hexdigest()[:16])
