# Builds the Windows x64 version from Linux:  sudo apt install mingw-w64 nsis && rustup target add x86_64-pc-windows-gnu && make installer
# On Windows with Visual Studio's C++ tools, plain "cargo build --release" works too.
TARGET = x86_64-pc-windows-gnu
VERSION = $(shell sed -n 's/^version = "\(.*\)"/\1/p' Cargo.toml | head -1)
OUT = build

all:
	cargo build --release --target $(TARGET)
	mkdir -p $(OUT)
	cp $(or $(CARGO_TARGET_DIR),target)/$(TARGET)/release/FeatherRust.exe $(OUT)/
installer: all
	cd ../cpp/installer && makensis -V2 -DAPP="Feather Rust" -DID=FeatherRust -DEXE=FeatherRust.exe -DWNDCLASS=FeatherRustWindow -DVERSION=$(VERSION) -DBIN=../../rust/$(OUT) setup.nsi
	cp ../third_party/THIRD-PARTY-NOTICES.txt $(OUT)/ && cp ../LICENSE $(OUT)/LICENSE.txt      # for the bare .exe
clean:
	cargo clean
	rm -rf $(OUT)
.PHONY: all installer clean
