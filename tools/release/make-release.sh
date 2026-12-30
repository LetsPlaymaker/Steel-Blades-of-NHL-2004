#!/usr/bin/env bash
# Builds the player package: release/Steel-Blades-of-NHL-2004-v<version>-windows-x64.zip (+ .sha256).
#   bash tools/release/make-release.sh 1.0
# Needs: MSVC 2022 (x86 tools) and the .NET 10 SDK. The package holds no game files.
set -euo pipefail
VERSION="${1:-1.0}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$ROOT/release"
NAME="Steel Blades of NHL 2004"
PKG="$OUT/$NAME"
ZIP="$OUT/Steel-Blades-of-NHL-2004-v$VERSION-windows-x64.zip"

echo "== renderer (d3d8.dll, 32-bit)"
cmd //c "$(cygpath -w "$ROOT/src/native/d3d8/build.cmd")"

echo "== launcher (self-contained, no .NET install needed)"
rm -rf "$PKG"
dotnet publish "$ROOT/src/SteelBlades.Launcher" -c Release -r win-x64 --self-contained true \
  -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -p:EnableCompressionInSingleFile=true \
  -p:DebugType=none -p:Version="$VERSION.0" -o "$PKG" >/dev/null
cp "$ROOT/work/build/d3d8/d3d8.dll" "$PKG/files/d3d8.dll"
mkdir -p "$PKG/DISCS"
cp "$ROOT/tools/release/DISCS-README.txt" "$PKG/DISCS/README.txt"
cp "$ROOT/tools/release/PACKAGE-README.txt" "$PKG/README.txt"
cp "$ROOT/LICENSE" "$PKG/LICENSE.txt"

echo "== zip"
rm -f "$ZIP" "$ZIP.sha256"
powershell -NoProfile -Command "Compress-Archive -Path '$(cygpath -w "$PKG")' -DestinationPath '$(cygpath -w "$ZIP")' -CompressionLevel Optimal"
( cd "$OUT" && sha256sum "$(basename "$ZIP")" > "$(basename "$ZIP").sha256" )
ls -la "$PKG" "$PKG/files" "$PKG/files/voice" "$PKG/DISCS"
cat "$ZIP.sha256"
