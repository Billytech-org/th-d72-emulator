#!/usr/bin/env python3
"""Chromium test of dist/th-d72-emulator.html from file:// with YOUR updater:
   D72_UPDATER=path/to/TH-D72_Main_V107E.zip python3 tests/ui_test.py [--shots DIR]
Checks: import -> worker boots a blank radio -> LCD shows the main screen; keys and dial change the LCD; real-time speed;
power off writes settings to IndexedDB; a reload starts from them; no network request at all; theme switch recolours."""
import os, sys, time, pathlib
from playwright.sync_api import sync_playwright
R = pathlib.Path(__file__).resolve().parent.parent; U = os.environ.get('D72_UPDATER')
if not U or not os.path.exists(U): print('SKIP: set D72_UPDATER to your TH-D72 updater (.zip or .exe)'); sys.exit(0)
shots = sys.argv[sys.argv.index('--shots') + 1] if '--shots' in sys.argv else None
fails = []
def check(ok, what): print(('PASS ' if ok else 'FAIL ') + what, flush=True); ok or fails.append(what)
def lit(p): return p.evaluate("(document.getElementById('ink').getAttribute('d')||'').split('M').length-1")
def until(p, js, sec, what):
    t = time.time()
    while time.time() - t < sec:
        if p.evaluate(js): return True
        time.sleep(0.2)
    return False
with sync_playwright() as pw:
    b = pw.chromium.launch(executable_path='/usr/bin/chromium', args=['--no-sandbox', '--autoplay-policy=no-user-gesture-required'])
    ctx = b.new_context(viewport={'width': 1300, 'height': 1000}); p = ctx.new_page(); reqs = []; errs = []
    p.on('request', lambda r: reqs.append(r.url) if not r.url.startswith(('file:', 'blob:', 'data:')) else None)
    p.on('pageerror', lambda e: errs.append(str(e))); p.on('console', lambda m: errs.append(m.text) if m.type == 'error' else None)
    p.goto((R / 'dist/th-d72-emulator.html').as_uri())
    p.set_input_files('#upd', U); t0 = time.time()
    check(until(p, 'window.D72_READY===true', 20, 'ready'), 'worker ready after import')
    check(until(p, "(document.getElementById('ink').getAttribute('d')||'').split('M').length>300", 60, 'lcd'), f'blank radio boots to a full screen ({time.time()-t0:.1f} s, {lit(p)} pixels)')
    time.sleep(4); a = p.evaluate("document.getElementById('ink').getAttribute('d')")
    if shots: p.screenshot(path=f'{shots}/main.png')
    p.keyboard.press('m'); time.sleep(2.5); m = p.evaluate("document.getElementById('ink').getAttribute('d')")
    check(m != a, 'MENU key changes the LCD')
    if shots: p.screenshot(path=f'{shots}/menu.png')
    p.keyboard.press('ArrowLeft'); time.sleep(1.5); p.keyboard.press('ArrowLeft'); time.sleep(1.5)
    x = p.evaluate("document.getElementById('ink').getAttribute('d')"); p.keyboard.press(']'); p.keyboard.press(']'); time.sleep(2)
    check(p.evaluate("document.getElementById('ink').getAttribute('d')") != x, 'dial changes the LCD')
    p.keyboard.press('l'); check(until(p, "document.getElementById('radio').classList.contains('lit')", 5, 'lamp'), 'LAMP lights the face')
    sp = p.evaluate("new Promise(ok=>{ const w=[]; const t=setInterval(()=>{},100); setTimeout(()=>{clearInterval(t); ok(document.getElementById('s').textContent)},3000); })")
    check('too slow' not in sp, f'real time kept (status: {sp!r})')
    p.select_option('#theme', 'silver'); check(p.evaluate("getComputedStyle(document.body).getPropertyValue('--body').trim()") == '#a7b0b6', 'theme switch sets the CSS variables')
    # power off -> settings saved -> reload starts from them (no RESETTING)
    p.evaluate("document.getElementById('pwr').dispatchEvent(new PointerEvent('pointerdown'))"); time.sleep(2.2); p.evaluate("document.getElementById('pwr').dispatchEvent(new PointerEvent('pointerup'))")
    check(until(p, "document.getElementById('s').textContent.startsWith('Switched off')", 15, 'off'), 'power key switches the radio off')
    time.sleep(1); n = p.evaluate("new Promise(ok=>{ const r=indexedDB.open('th-d72-emulator',1); r.onsuccess=()=>{ const g=r.result.transaction('kv').objectStore('kv').get('settings'); g.onsuccess=()=>ok(g.result?g.result.length:0); }; })")
    check(n == 65536 + 0x100000, f'settings in IndexedDB ({n} bytes)')
    p.reload(); t0 = time.time()
    check(until(p, 'window.D72_READY===true', 20, 'ready2'), 'reload starts with the stored firmware, no file picked')
    check(until(p, "(document.getElementById('ink').getAttribute('d')||'').split('M').length>200", 30, 'lcd2'), f'restored radio shows its screen ({time.time()-t0:.1f} s)')
    if shots: p.screenshot(path=f'{shots}/restored.png')
    check(not reqs, f'no network requests ({len(reqs)})'); check(not errs, 'no page errors ' + ' | '.join(errs[:3]))
    b.close()
print('UI test:', 'FAIL' if fails else 'PASS'); sys.exit(1 if fails else 0)
