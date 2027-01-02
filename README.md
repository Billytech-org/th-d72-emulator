# TH-D72 emulator

Runs the real main firmware of the TH-D72 dual-band APRS handheld in your web browser (or as a Windows program), behind a front
panel you can click. Every dot on the display comes from the firmware.

**Status: experimental.**

**There is nothing from Kenwood in here.** You load the firmware updater that Kenwood published for the radio. It is unpacked on
your computer and never uploaded; the page is not allowed to make network connections. The radio's boot code is not in the
updater and is not needed: a few bytes of our own stand in for it.

## Use it

1. Open `dist/th-d72-emulator.html` in Chrome or Edge. It is one file and works offline, also from a local folder.
   (Tested in Chromium. Firefox and Safari have not been tried.)
2. Choose your updater: the "Main" firmware, for example V1.10, `TH-D72_Main_V110E.zip` or the `.exe` inside it.
3. The first start sets up a blank radio ("RESETTING"), like a factory reset. Next time the page remembers the firmware and the
   radio's settings (in the browser's own storage) and goes straight to the radio.

| To do this | Do that |
|---|---|
| Press a key | Click it, or use the computer keys shown next to the radio |
| Turn the tuning knob | Scroll over it, drag up and down, or `[` `]` |
| Transmit | Hold the side PTT key, or hold Space |
| Switch on or off | Hold the power key (or the Power button) for a second. Switching off saves the settings, as on the radio |
| Change the look | "Look": Night (the default), Silver, Ice |

Sound: press **Speaker**. Band A hears what you give it under **Receiver audio**: a sound file, or the microphone / line input
(for example the FM audio of an SDR). The squelch opens on band-limited sound and closes on hiss or silence, like the radio's.
**Practice signals** (on by default) put a small made-up APRS band on the air (stations N0CALL-1, -7, -9 and N0TEST, positions
in the open Atlantic) and, once a minute, a voice-like FM signal with an 88.5 Hz tone, so tone squelch can be tried.

## What works, and what doesn't

Works: every key, the knob, the display and its lamp, the A/B LEDs, menus, memories, scanning, tone and DCS squelch, the speaker
with key beeps, receiver audio into band A, APRS reception, power off and on with the settings kept. The firmware's own
behaviour is the same as in our native build, bit for bit (see Tests).

Doesn't yet (in the page): the transmitted audio is not played anywhere, the PC/USB port and the GPS receiver are not connected
(the native build has both), band B receives no outside audio, and Sky Command needs a Transporter that the page does not have.
The radio's RF side is a stand-in, so it shows how the radio behaves, not how well it hears.

V1.07, V1.08 and V1.10 are the tested versions. V1.03, V1.05 and V1.06 are recognised and start, but are otherwise untested; anything else is
refused or marked "modified".

## Build it

    pip install ziglang==0.13.0          # C to WebAssembly compiler (newer zig may not run on old Linux kernels)
    make -C engine wasm                  # browser engine -> engine/engine.wasm
    python3 build.py                     # -> dist/th-d72-emulator.html
    sh windows/build.sh                  # Windows installer (needs makensis, Pillow) -> windows/build/

    make -C engine                       # optional: native emulator, needs gcc and zlib
    node tools/import.cjs TH-D72_Main_V107E.zip local/v107.bin     # the image from YOUR updater, for tests and the native build
    D72_IMAGE=local/v107.bin node tests/native_vs_wasm.cjs         # native and browser engine: same screens, same EEPROM
    D72_IMAGE=local/v107.bin node tests/audio_test.cjs             # squelch, tone squelch, speaker, practice signals
    D72_UPDATER=TH-D72_Main_V107E.zip python3 tests/ui_test.py     # the page in Chromium
    sh windows/test_wine.sh              # install, check and uninstall under Wine
    sh tools/verify_sim.sh               # sim/ = GNU gdb 14.2 sim/m32c + our fixes, nothing else
    D72_IMAGES=local python3 tools/release_check.py               # run before publishing anything

How it works: [docs/HOW_IT_WORKS.md](docs/HOW_IT_WORKS.md).

GPL-3.0-or-later (the CPU core comes from the GNU simulator). Not affiliated with, endorsed by or supported by JVCKENWOOD;
see [NOTICE](NOTICE).
