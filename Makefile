CXX := clang++
CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -Wpedantic -fstack-protector-strong -mmacosx-version-min=13.0
PREFIX = .build/local
LIBS = $(PREFIX)/lib/libarchive.a $(PREFIX)/lib/libzstd.a $(PREFIX)/lib/libsodium.a -liconv
SOURCES = Sources/Main.cpp Sources/Stream.cpp Sources/Archive.cpp Sources/Files.cpp

veilstone: $(SOURCES) Sources/Veilstone.hpp $(PREFIX)/.ready
	$(CXX) $(CXXFLAGS) -I$(PREFIX)/include $(SOURCES) $(LIBS) -Wl,-dead_strip -o .build/veilstone
	codesign --force --sign - --identifier local.veilstone.cli .build/veilstone
	cp .build/veilstone veilstone

$(PREFIX)/.ready: scripts/deps.sh
	sh scripts/deps.sh

.PHONY: test
test: veilstone
	python3 tests/test_cli.py

WIN = .build/windows
MINGW = $(WIN)/tools/llvm-mingw-20261215-ucrt-macos-universal/bin
WSODIUM = $(WIN)/tools/libsodium-win64
WSOURCES = Sources/Main.cpp Sources/Stream.cpp Sources/Archive.cpp Sources/Windows.cpp

.PHONY: windows
windows: veilstone.exe

$(WIN)/.ready: scripts/windows-deps.sh
	sh scripts/windows-deps.sh

veilstone.exe: $(WSOURCES) Sources/Veilstone.hpp Makefile $(WIN)/.ready
	$(MINGW)/x86_64-w64-mingw32-clang++ -std=c++20 -O2 -Wall -Wextra -Wpedantic \
		-D_WIN32_WINNT=0x0A00 -DNOMINMAX -DUNICODE -D_UNICODE -DSODIUM_STATIC -DLIBARCHIVE_STATIC \
		-I$(WSODIUM)/include -I$(WIN)/deps/libarchive-3.8.12/libarchive \
		-static -municode -fstack-protector-strong -Wl,--gc-sections,--nxcompat,--dynamicbase,--high-entropy-va -s \
		$(WSOURCES) $(WIN)/deps/archive-build/libarchive/libarchive_static.a \
		$(WIN)/deps/zstd-build/lib/libzstd.a $(WSODIUM)/lib/libsodium.a \
		-ladvapi32 -lbcrypt -o $(WIN)/veilstone.exe
	cp $(WIN)/veilstone.exe veilstone.exe
