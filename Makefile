CXX := clang++
CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -Wpedantic -fstack-protector-strong -ISources -I.build
PREFIX = .build/local
MACFLAGS = $(CXXFLAGS) -mmacosx-version-min=13.0 -I$(PREFIX)/include -Wl,-dead_strip
LIBS = $(PREFIX)/lib/libarchive.a $(PREFIX)/lib/libzstd.a $(PREFIX)/lib/libsodium.a -liconv
CORE = Sources/Operation.cpp Sources/Stream.cpp Sources/Archive.cpp
DESKTOP = Desktop/Interface.cpp Desktop/Session.cpp
META = VERSION LICENSE scripts/metadata.py
HEADERS = Sources/Veilstone.hpp .build/BuildInfo.h Makefile
APP = Veilstone.app/Contents

.PHONY: all app test windows
all: veilstone app

.build/BuildInfo.h: $(META)
	python3 scripts/metadata.py

.build/art.ready: $(META) scripts/artwork.swift $(wildcard Desktop/Art/*.svg)
	mkdir -p .build/art .build/Veilstone.iconset
	swift -module-cache-path .build/module-cache scripts/artwork.swift
	python3 scripts/metadata.py art
	touch $@

veilstone: Sources/Main.cpp $(CORE) Sources/Files.cpp $(HEADERS) $(PREFIX)/.ready
	$(CXX) $(MACFLAGS) Sources/Main.cpp $(CORE) Sources/Files.cpp $(LIBS) -o .build/veilstone
	codesign --force --sign - --identifier local.veilstone.cli .build/veilstone
	cp .build/veilstone veilstone

app: $(APP)/_CodeSignature/CodeResources

$(APP)/_CodeSignature/CodeResources: Desktop/Mac.mm Desktop/Interface.hpp $(DESKTOP) $(CORE) Sources/Files.cpp $(HEADERS) $(PREFIX)/.ready .build/art.ready $(wildcard Notices/*.txt)
	$(CXX) $(MACFLAGS) -fobjc-arc -framework AppKit Desktop/Mac.mm $(DESKTOP) $(CORE) Sources/Files.cpp $(LIBS) -o .build/Veilstone-Mac
	mkdir -p $(APP)/MacOS $(APP)/Resources
	cp .build/Veilstone-Mac $(APP)/MacOS/Veilstone
	cp .build/Info.plist $(APP)/
	cp -R .build/art .build/Veilstone.icns LICENSE Notices $(APP)/Resources/
	codesign --force --sign - Veilstone.app

$(PREFIX)/.ready: scripts/deps.sh
	sh scripts/deps.sh

test: all .build/test-desktop
	python3 tests/test_cli.py
	.build/test-desktop

.build/test-desktop: tests/test_desktop.cpp Desktop/Interface.hpp $(DESKTOP) $(CORE) Sources/Files.cpp $(HEADERS) $(PREFIX)/.ready
	$(CXX) $(MACFLAGS) -IDesktop tests/test_desktop.cpp $(DESKTOP) $(CORE) Sources/Files.cpp $(LIBS) -o $@

WIN = .build/windows
MINGW = $(WIN)/tools/llvm-mingw-20261215-ucrt-macos-universal/bin
WSODIUM = $(WIN)/tools/libsodium-win64
WCXX = $(MINGW)/x86_64-w64-mingw32-clang++
WRES = $(MINGW)/x86_64-w64-mingw32-windres
WFLAGS = $(CXXFLAGS) -D_WIN32_WINNT=0x0A00 -DNOMINMAX -DUNICODE -D_UNICODE -DSODIUM_STATIC -DLIBARCHIVE_STATIC \
	-I$(WSODIUM)/include -I$(WIN)/deps/libarchive-3.8.12/libarchive \
	-static -municode -Wl,--gc-sections,--nxcompat,--dynamicbase,--high-entropy-va -s
WLIBS = $(WIN)/deps/archive-build/libarchive/libarchive_static.a \
	$(WIN)/deps/zstd-build/lib/libzstd.a $(WSODIUM)/lib/libsodium.a -ladvapi32 -lbcrypt

windows: veilstone.exe Veilstone-Desktop.exe

$(WIN)/.ready: scripts/windows-deps.sh
	sh scripts/windows-deps.sh

veilstone.exe: Sources/Main.cpp $(CORE) Sources/Windows.cpp $(HEADERS) $(WIN)/.ready
	$(WRES) .build/veilstone.rc $(WIN)/cli.o
	$(WCXX) $(WFLAGS) Sources/Main.cpp $(CORE) Sources/Windows.cpp $(WIN)/cli.o $(WLIBS) -o $(WIN)/veilstone.exe
	cp $(WIN)/veilstone.exe $@

Veilstone-Desktop.exe: windows/Desktop.manifest Desktop/Windows.cpp Desktop/Interface.hpp $(DESKTOP) $(CORE) Sources/Windows.cpp $(HEADERS) $(WIN)/.ready .build/art.ready
	$(WRES) .build/Veilstone-Desktop.rc $(WIN)/gui.o
	$(WCXX) $(WFLAGS) -mwindows Desktop/Windows.cpp $(DESKTOP) $(CORE) Sources/Windows.cpp $(WIN)/gui.o \
		$(WLIBS) -lgdiplus -lcomctl32 -lole32 -luuid -lshlwapi -lshell32 -lgdi32 -o $(WIN)/Veilstone-Desktop.exe
	cp $(WIN)/Veilstone-Desktop.exe $@

$(WIN)/test-desktop.exe: tests/test_desktop.cpp Desktop/Interface.hpp $(DESKTOP) $(CORE) Sources/Windows.cpp $(HEADERS) $(WIN)/.ready
	$(WCXX) $(filter-out -municode,$(WFLAGS)) -IDesktop tests/test_desktop.cpp $(DESKTOP) $(CORE) Sources/Windows.cpp $(WLIBS) -o $@
