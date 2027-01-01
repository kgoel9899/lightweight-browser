# Cross-compile for Windows x64 from Linux:  sudo apt install mingw-w64 libz-mingw-w64-dev nsis && make installer
CXX      = x86_64-w64-mingw32-g++-posix
WINDRES  = x86_64-w64-mingw32-windres
CXXFLAGS = -std=c++20 -O2 -Wall -Wextra -Wno-missing-field-initializers -Wno-unknown-pragmas -Wno-cast-function-type \
           -ffunction-sections -fdata-sections -DUNICODE -D_UNICODE
LDFLAGS  = -municode -mwindows -static -static-libgcc -static-libstdc++ $(STRIP) -Wl,--gc-sections -Wl,--dynamicbase,--nxcompat,--high-entropy-va
LIBS     = -lgdiplus -lcomctl32 -lcomdlg32 -ldwmapi -lmsimg32 -lshlwapi -lshell32 -lole32 -loleaut32 -luuid \
           -lwinhttp -lbcrypt -lcrypt32 -lversion -lpsapi -lgdi32 -luser32 -ladvapi32 -lz
STRIP    = -s
OUT      = build
WV2      = third_party/webview2
SRC      = app last window tabs cookies omnibox find menus pages extensions adblock passwords import crx store gfx util json wv2
OBJ      = $(SRC:%=$(OUT)/%.o) $(OUT)/loader.o $(OUT)/res.o

all: $(OUT)/Feather.exe
$(OUT):
	mkdir -p $(OUT)
$(OUT)/%.o: src/%.cpp $(wildcard src/*.h) | $(OUT)
	$(CXX) $(CXXFLAGS) -c $< -o $@
$(OUT)/loader.o: $(WV2)/WebView2Loader.cpp | $(OUT)      # third-party code: built quietly
	$(CXX) -std=c++17 -O2 -w -DUNICODE -D_UNICODE -c $< -o $@
$(OUT)/res.o: src/app.rc src/app.manifest src/app.ico ../shared/pages.html ../shared/popup.js ../shared/fill.js ../shared/adblock.zip | $(OUT)
	$(WINDRES) -I src src/app.rc -O coff -o $@
$(OUT)/Feather.exe: $(OBJ)
	$(CXX) -o $@ $(OBJ) $(LDFLAGS) $(LIBS)
installer: all
	cd installer && makensis -V2 -DBIN=../$(OUT) setup.nsi
	cp ../third_party/THIRD-PARTY-NOTICES.txt $(OUT)/ && cp ../LICENSE $(OUT)/LICENSE.txt      # for the bare .exe
clean:
	rm -rf $(OUT)
.PHONY: all installer clean
