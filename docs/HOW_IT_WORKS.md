# How it works

## The radio

The TH-D72's main processor is a Renesas M16C/65 microcontroller. Its firmware (720,896 bytes) sits at addresses 0x40000 to
0xEFFFF. Around it the radio has a 120 x 48 dot LCD, a key matrix, a rotary encoder, a serial EEPROM (64 KB, the settings and
memories) and a serial flash (the track log and more), a separate chip for the packet modem (TNC), a GPS receiver, and a second
small processor on the RF side that tunes the receivers and keys the transmitter.

The emulator runs the firmware itself, instruction by instruction, and imitates the hardware around it closely enough that
the firmware cannot tell the difference.

## The parts

* **CPU** (`sim/`): the M16C core of the GNU simulator (from GNU gdb 14.2), with seven fixes for this CPU: interrupt frames,
  far jumps, bit addresses, flags after far loads, the interrupt priority level. `sim/d72-fixes.patch` is the exact list.
* **Hardware** (`engine/`, our own): the memory map and peripheral registers (`d72mem.c`, `d72hw.c`): timers, interrupts,
  serial ports, A/D converter, ports, keys; the LCD controller (`lcd.c`); the EEPROM and serial flash (`eeprom.c`); stand-ins
  for the TNC chip (`tnc.c`), the RF processor (`rfmcu.c`) and the clock chip (`rtc.c`); and the sound paths (`audio.c`,
  `afsk.c`): speaker, key beeps, received audio, CTCSS/DCS, the 1200/9600 baud packet modem.
* **Boot** (`d72emu.c`, `standin_boot`): the radio's boot block is not in Kenwood's updater. It is not needed: the firmware
  starts at a known address, so a vector table of our own points there. A blank EEPROM is fine: the firmware sets it up
  itself on the first start, as after a factory reset.
* **Native program** (`d72emu.c`): runs a key script, writes screenshots and sound files, and can open the PC port and a KISS
  port on TCP. Used for development and to check the browser build.
* **Browser engine** (`web.c`): the same files compiled to WebAssembly with zig (clang). It includes `d72emu.c`, so the run
  loop and the boot are the same code. It exports a handful of functions: prepare, start, run N instructions, key, pin,
  encoder, volume, LCD, speaker samples, receiver and microphone input.

## The page

One HTML file holds everything: the page, the drawing of the radio, the importer and a Web Worker with the engine (as base64).

* **Importer** (`web/firmware.js`): opens the `.zip`, finds the updater program in it, and inside that the firmware. Kenwood
  keeps it as lines of scrambled hexadecimal text; the importer unscrambles them with a running key, checks every record's
  checksum, and puts the 32-byte records in place. A CRC-32 of the result tells which version it is, and whether it is
  exactly as Kenwood published it.
* **Worker** (`web/worker.js`): runs the engine in 10 ms slices of radio time and keeps it in step with the clock
  (3.6864 million instructions per second of radio time). It sends the LCD when it changes, the lamp and LEDs, and the
  speaker sound at 16 kHz; it takes keys, the knob, PTT, power, volume, and receiver audio at 48 kHz. If the computer is too
  slow it gives the lost time up instead of rushing, and says so. When the radio switches off it hands the EEPROM and serial
  flash to the page, which keeps them in IndexedDB.
* **Face** (`web/face.js`): an original vector drawing of the radio. All its colours are CSS variables, so a theme is just a
  set of variables (`web/style.css`). The maker's logo is not drawn.
* **Practice signals** (`web/signals.js`): APRS position packets from made-up stations go straight to the TNC stand-in; the
  voice-like signal (a gliding pitch with two formants and a syllable rhythm, plus an 88.5 Hz sub-tone) goes in as band A audio.

The page's security policy forbids network connections, so nothing can leave the computer.

## Windows

`windows/` builds a small installer with NSIS. It installs the same HTML file for the current user only (no administrator
rights), with an icon of our own, Start menu and Desktop shortcuts that open it in an Edge app window
(`msedge --app=file:///…`), and an uninstaller.

## Tests

* `tests/native_vs_wasm.cjs`: six key scripts (boot, menu, frequency entry and knob, power off/on, switch off, start from saved
  settings) on the native and the browser engine; the LCD and the EEPROM must be identical. They are.
* `tests/audio_test.cjs`: squelch opens on a signal and closes after it; tone squelch opens on the right tone only; the
  speaker streams 16,000 samples per second; practice packets and voice arrive.
* `tests/ui_test.py`: the page in Chromium from `file://`: import, first start, keys, knob, lamp, real-time speed, themes,
  power off saves, reload restores, no network requests, no errors.
* `tools/release_check.py`: refuses any file that shares a 16-byte run with your firmware images (also inside the base64
  engine), updater text, private paths, addresses and e-mail addresses.
