#!/bin/sh
# Cross-compiles StreamSend.vst3 for Windows x64 from Linux/macOS with clang + lld.
# No Windows SDK, VST3 SDK or C runtime needed.
set -e
cd "$(dirname "$0")"
OUT=build
mkdir -p "$OUT"
llvm-dlltool -m i386:x86-64 -d src/kernel32.def -l "$OUT/kernel32.lib"
llvm-dlltool -m i386:x86-64 -d src/ole32.def -l "$OUT/ole32.lib"
clang++ --target=x86_64-pc-windows-msvc -std=c++17 -O2 -ffreestanding -fno-exceptions -fno-rtti \
  -fno-asynchronous-unwind-tables -mno-stack-arg-probe -fms-extensions -Wall -Wno-misleading-indentation \
  -c src/streamsend.cpp -o "$OUT/streamsend.obj"
lld-link /dll /nodefaultlib /entry:DllMain /subsystem:windows /machine:x64 /noimplib /Brepro \
  /out:"$OUT/StreamSend.dll" "$OUT/streamsend.obj" "$OUT/kernel32.lib" "$OUT/ole32.lib"
B="$OUT/StreamSend.vst3/Contents/x86_64-win"
mkdir -p "$B"
cp "$OUT/StreamSend.dll" "$B/StreamSend.vst3"
echo "Built $B/StreamSend.vst3"
