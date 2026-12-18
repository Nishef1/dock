# LiteDock - build with MinGW-w64 (cross-compile from Linux/macOS, or MSYS2 on Windows)
#   make                 -> build/dock.exe
#   make CROSS=          -> use plain gcc/windres (MSYS2 MINGW64 shell)
CROSS   ?= x86_64-w64-mingw32-
CC      := $(CROSS)gcc
WINDRES := $(CROSS)windres

CFLAGS  ?= -O2 -std=c11 -Wall -Wextra -municode -DUNICODE -D_UNICODE \
           -ffunction-sections -fno-ident
LDFLAGS ?= -municode -mwindows -s -Wl,--gc-sections -static-libgcc
LIBS    := -luser32 -lgdi32 -lshell32 -lole32 -ldwmapi -lversion -ladvapi32

SRC := src/main.c src/render.c src/icons.c src/apps.c src/config.c
OBJ := $(patsubst src/%.c,build/%.o,$(SRC)) build/dock.res.o

build/dock.exe: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

build/%.o: src/%.c src/dock.h | build
	$(CC) $(CFLAGS) -c $< -o $@

build/dock.res.o: res/dock.rc res/dock.manifest | build
	$(WINDRES) -I res res/dock.rc -O coff -o $@

build:
	mkdir -p build

clean:
	rm -rf build

.PHONY: clean
