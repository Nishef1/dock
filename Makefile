# Convenience wrapper around CMake (cross-compiles with MinGW-w64 on Linux/macOS).
#   make          -> build/dock.exe
#   make NATIVE=1 -> no toolchain file (MSYS2 UCRT64/MINGW64 shell on Windows)
BUILD ?= build
ifeq ($(NATIVE),)
TOOLCHAIN := -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake
endif

$(BUILD)/dock.exe: FORCE
	cmake -S . -B $(BUILD) -G Ninja -DCMAKE_BUILD_TYPE=Release $(TOOLCHAIN)
	cmake --build $(BUILD)

clean:
	rm -rf $(BUILD)

.PHONY: clean FORCE
FORCE:
