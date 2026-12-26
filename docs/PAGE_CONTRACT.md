# Page / engine contract (for anyone drawing another face)

The worker is the `<script type="text/plain" id="worker-src">` in `dist/th-d72-emulator.html` (or `web/worker.js` with
`web/wasi.js`, `web/signals.js` and a `D72_WASM` base64 string in front). Start it from a Blob URL. No SharedArrayBuffer, no
special headers, no network; it works from `file://`.

In:
* `{t:'load', image:ArrayBuffer, settings?:ArrayBuffer}`: image = `importUpdater(file).image` (720,896 bytes); settings = what an
  earlier `saved` message gave (EEPROM 64 KB + serial flash 1 MB). Without settings the radio starts blank and sets itself up.
* `{t:'key', k, down}` with k one of `0`-`9` `F` `ENT` `UP` `DOWN` `AB` `MENU` `VFO` `MR` `CALL` `MHZ` `ESC` `OK` `MONI` `LAMP`
  (aliases `MARK` `TNC` `POS` `MSG` `LIST` `BCON` `REV` `TONE` = 1-8), and `PTT` / `PWR`. A press lasts at least 120 ms.
* `{t:'encoder', steps}` (+ = clockwise), `{t:'volume', v:0..200}` (100 = normal), `{t:'ptt', down}`, `{t:'power', down}`
  (hold about 1 s to switch on or off), `{t:'rx', pcm:Int16Array}` receiver audio for band A at 48 kHz, `{t:'mic', pcm}`
  microphone at 48 kHz, `{t:'pause'}`, `{t:'resume'}`, `{t:'save'}`, `{t:'speed', max:bool}`, `{t:'signals', on:bool}`.

Out:
* `{t:'ready', fresh}`; `{t:'frame', w:120, h:48, bits:Uint8Array}` (one byte per dot, 1 = dark, row by row; sent on change);
  `{t:'audio', rate:16000, pcm:Int16Array}` (speaker); `{t:'stat', lamp, a, b, leds:{a,b}, tx, off, sq, speed}` (on change and
  every second; tx: 0 none, 1 voice, 2/3 packet on band A/B; speed = radio seconds per wall second);
  `{t:'saved', settings:Uint8Array, auto?}` (after `save`, and by itself whenever the radio is switched off); `{t:'error', text}`.

Importer: `importUpdater(ArrayBuffer|Uint8Array|File)` from `web/firmware.js` resolves to
`{model:'TH-D72', version, kind:'stock'|'modified', tested, image, note}` or throws an Error with a text for the user.

Themes: `web/face.js` draws with the CSS variables in `web/style.css` (`--body*`, `--face*`, `--key*`, `--legend*`, `--fkey*`,
`--lcd*`, `--ink*`, `--lamp*`, `--led-*`). A theme is a class on `<body>` that sets them.
