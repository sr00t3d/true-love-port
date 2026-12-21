#!/bin/bash
# Build the three TrueLove distribution files:
#   1. TrueLove-Linux-instalar.sh        (embedded AppImage)
#   2. TrueLove-Converter-Pkg-PS3-PS4.exe
#   3. TrueLove-Atualizar-Engine-Windows.exe
# None of them contains any game files: users bring their own
# original copy, checked by size and SHA-256 at runtime.
#
# Prerequisites in a user folder (no system packages):
#   LLVM_MINGW   extracted llvm-mingw (x86_64-w64-mingw32-clang++)
#   APPIMAGE     clean AppImage of the Linux port
#   WIN_STAGE    folder of the clean Windows zip (TrueLove.exe + DLLs)
#   PS3_PKGDIR   ps3/build/pkg from the PS3 build (template without the game)
#   PS4_DIR      ps4/ folder with eboot.bin, sce_sys, sce_module, assets
#   OPENORBIS_WIN  OpenOrbis bin/windows (create-gp4, PkgTool.Core)
#   DIST_DIR     where the three files are created
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
VERSION="$(cat "$ROOT/VERSION")"
: "${LLVM_MINGW:?set LLVM_MINGW}"
: "${APPIMAGE:?set APPIMAGE}"
: "${WIN_STAGE:?set WIN_STAGE}"
: "${PS3_PKGDIR:?set PS3_PKGDIR}"
: "${PS4_DIR:?set PS4_DIR}"
: "${OPENORBIS_WIN:?set OPENORBIS_WIN}"
DIST_DIR="${DIST_DIR:-$ROOT/dist}"
mkdir -p "$DIST_DIR"
CXX="$LLVM_MINGW/bin/x86_64-w64-mingw32-clang++"
CXXFLAGS="-O2 -std=c++17 -static -Wall"

# 1. Linux installer: script + AppImage in base64 after __PAYLOAD__.
LINUX_SH="$DIST_DIR/TrueLove-Linux-instalar.sh"
cp "$HERE/instalar-truelove-linux.sh" "$LINUX_SH"
base64 -w 76 "$APPIMAGE" >> "$LINUX_SH"
chmod +x "$LINUX_SH"
echo "1. $LINUX_SH"

# 2. PS3/PS4 pkg converter.
CONVERSOR="$DIST_DIR/TrueLove-Converter-Pkg-PS3-PS4.exe"
"$CXX" $CXXFLAGS -o "$CONVERSOR" "$HERE/converter-pkg.cpp" \
  -lbcrypt -lshell32 -lole32
# PS4 template without the game: only the port files.
PS4_STAGE="$(mktemp -d)"
mkdir -p "$PS4_STAGE/sce_sys/about" "$PS4_STAGE/sce_module" "$PS4_STAGE/assets/misc"
cp "$PS4_DIR/eboot.bin" "$PS4_STAGE/"
cp "$PS4_DIR/sce_sys/param.sfo" "$PS4_DIR/sce_sys/icon0.png" \
   "$PS4_DIR/sce_sys/pic0.png" "$PS4_DIR/sce_sys/pic1.png" "$PS4_STAGE/sce_sys/"
cp "$PS4_DIR/sce_sys/about/right.sprx" "$PS4_STAGE/sce_sys/about/"
cp "$PS4_DIR/sce_module/libc.prx" "$PS4_DIR/sce_module/libSceFios2.prx" \
   "$PS4_STAGE/sce_module/"
cp "$PS4_DIR/assets/misc/Datebr" "$PS4_STAGE/assets/misc/"
FERR_STAGE="$(mktemp -d)"
cp "$OPENORBIS_WIN/create-gp4.exe" "$OPENORBIS_WIN/PkgTool.Core.exe" \
   "$OPENORBIS_WIN/PkgTool.Core.dll" "$OPENORBIS_WIN/LibOrbisPkg.dll" \
   "$OPENORBIS_WIN/LibOrbisPkg.Core.dll" \
   "$OPENORBIS_WIN/PkgTool.Core.runtimeconfig.json" \
   "$OPENORBIS_WIN/LICENSE.txt" "$FERR_STAGE/"
DOTNET_ARG=""
[ -n "${DOTNET_ZIP:-}" ] && DOTNET_ARG="dotnet=$DOTNET_ZIP"
python3 "$HERE/montar_payload.py" "$CONVERSOR" \
  "ps3=$PS3_PKGDIR" "ps4=$PS4_STAGE" "ferramentas=$FERR_STAGE" $DOTNET_ARG
rm -rf "$PS4_STAGE" "$FERR_STAGE"
echo "2. $CONVERSOR"

# 3. Windows engine updater.
ATUALIZADOR="$DIST_DIR/TrueLove-Atualizar-Engine-Windows.exe"
"$CXX" $CXXFLAGS -o "$ATUALIZADOR" "$HERE/atualizar-engine-windows.cpp" \
  -lbcrypt -lshell32 -lole32
ENG_STAGE="$(mktemp -d)"
cp "$WIN_STAGE/TrueLove.exe" "$WIN_STAGE/SDL2.dll" \
   "$WIN_STAGE/SDL2_mixer.dll" "$ENG_STAGE/"
mkdir -p "$ENG_STAGE/lang/pt-br-propria" "$ENG_STAGE/licenses"
cp "$WIN_STAGE/lang/pt-br-propria/Datebr" "$ENG_STAGE/lang/pt-br-propria/"
cp "$WIN_STAGE/licenses/"* "$ENG_STAGE/licenses/"
python3 "$HERE/montar_payload.py" "$ATUALIZADOR" "engine=$ENG_STAGE"
rm -rf "$ENG_STAGE"
echo "3. $ATUALIZADOR"

sha256sum "$LINUX_SH" "$CONVERSOR" "$ATUALIZADOR"
ls -lh "$LINUX_SH" "$CONVERSOR" "$ATUALIZADOR"
