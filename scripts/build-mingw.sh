#!/usr/bin/env bash
# Cross-compile dimmer.exe for Windows from macOS/Linux using mingw-w64.
#   macOS:  brew install mingw-w64
#   Ubuntu: sudo apt install mingw-w64
# Output: build/dimmer.exe (64-bit, statically linked, no runtime needed)
set -euo pipefail
cd "$(dirname "$0")/.."
CXX=${CXX:-x86_64-w64-mingw32-g++}
WINDRES=${WINDRES:-x86_64-w64-mingw32-windres}
mkdir -p build

# dimmer.rc is UTF-16 (Visual Studio default); windres wants UTF-8/ASCII
iconv -f UTF-16LE -t UTF-8 src/dimmer.rc | sed '1s/^\xEF\xBB\xBF//' | sed 's/"winres.h"/<winresrc.h>/' > build/dimmer.rc
cp src/dimmer.ico src/resource.h scripts/dimmer.manifest build/
# MSVC embeds the common-controls v6 manifest via #pragma; mingw needs it as a resource
echo '1 24 "dimmer.manifest"' >> build/dimmer.rc
"$WINDRES" -I build build/dimmer.rc -O coff -o build/dimmer.res.o

"$CXX" -std=c++17 -O2 -Wall -Wno-deprecated-declarations -municode -mwindows \
    -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_CRT_SECURE_NO_WARNINGS \
    src/main.cpp src/Monitor.cpp src/Overlay.cpp src/TrayMenu.cpp src/SettingsWindow.cpp src/AreaPicker.cpp src/Diagnostics.cpp src/Util.cpp \
    build/dimmer.res.o \
    -s -static -static-libgcc -static-libstdc++ \
    -lcomctl32 -lgdi32 -luser32 -lshell32 -lcomdlg32 -ldbghelp -lpsapi -lwevtapi \
    -o build/dimmer.exe

echo "built: build/dimmer.exe"
