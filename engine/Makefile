# TH-D72 emulator engine.
#   make          native command-line emulator (d72emu), needs gcc and zlib
#   make wasm     browser engine (engine.wasm), needs zig 0.13.0 (pip install ziglang==0.13.0)
SIM    = ../sim
CC     = gcc
CFLAGS = -O3 -g -w -I. -I$(SIM)
ZIG   ?= python3 -m ziglang
CORE   = d72mem.c d72hw.c lcd.c eeprom.c tnc.c rfmcu.c rtc.c afsk.c audio.c
SIMC   = $(SIM)/reg.c $(SIM)/srcdest.c $(SIM)/misc.c $(SIM)/int.c
OBJ    = build/r8c.o build/reg.o build/srcdest.o build/misc.o build/int.o \
         $(patsubst %.c,build/%.o,$(CORE)) build/bootprog.o build/live.o build/d72emu.o
all: d72emu
build/opc2c: $(SIM)/opc2c.c | build
	$(CC) -O1 -w -I. -o $@ $<
build/r8c.c: $(SIM)/r8c.opc build/opc2c
	build/opc2c -l build/r8c.log $< > $@
build/r8c.o: build/r8c.c ; $(CC) $(CFLAGS) -c -o $@ $<
build/%.o: $(SIM)/%.c | build ; $(CC) $(CFLAGS) -c -o $@ $<
build/%.o: %.c d72hw.h | build ; $(CC) $(CFLAGS) -c -o $@ $<
build: ; mkdir -p build
d72emu: $(OBJ) ; $(CC) $(CFLAGS) -o $@ $(OBJ) -lz -lm
wasm: engine.wasm
engine.wasm: web.c $(CORE) $(SIMC) build/r8c.c d72hw.h
	$(ZIG) cc -target wasm32-wasi -mexec-model=reactor -DD72_WEB -include webstub.h -O3 -w -I. -I$(SIM) -flto -s \
	  -Wl,--export-memory -o $@ web.c $(CORE) $(SIMC) build/r8c.c
clean: ; rm -rf build d72emu engine.wasm
.PHONY: all wasm clean
