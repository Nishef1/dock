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
