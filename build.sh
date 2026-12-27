#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
WEBVIEW2_INCLUDE="${WEBVIEW2_INCLUDE:-$ROOT/native}"
if [[ ! -f "$ROOT/native/WebView2Loader.dll" ]]; then
  echo "native/WebView2Loader.dll is required." >&2
  exit 1
fi
mkdir -p "$ROOT/out"
cd "$ROOT/native"
mkdir -p "$ROOT/out/include"
printf '#include <eventtoken.h>
' > "$ROOT/out/include/EventToken.h"
x86_64-w64-mingw32-windres --codepage=65001 -I"$ROOT/native" app.rc -O coff -o app.res
x86_64-w64-mingw32-g++ -std=c++17 -Os -s -Wall -Wextra \
  -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 \
  -I"$ROOT/out/include" -isystem "$WEBVIEW2_INCLUDE" -I"$ROOT/native" \
  main.cpp app.res -mwindows -municode -static \
  -ldwmapi -lgdi32 -lole32 -loleaut32 -lshell32 -lshlwapi -luser32 -lwinhttp -luuid -ladvapi32 \
  -o "$ROOT/out/SM-Teacher-Setup.exe"
file "$ROOT/out/SM-Teacher-Setup.exe"
