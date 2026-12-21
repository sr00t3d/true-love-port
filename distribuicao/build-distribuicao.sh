#!/bin/bash
# Build dos tres arquivos de distribuicao do TrueLove:
#   1. TrueLove-Linux-instalar.sh        (AppImage embutido)
#   2. TrueLove-Converter-Pkg-PS3-PS4.exe
#   3. TrueLove-Atualizar-Engine-Windows.exe
# Nenhum deles contem arquivo do jogo: quem usa traz a copia
# original dele, conferida por tamanho e SHA-256 na execucao.
#
# Pre-requisitos em pasta do usuario (sem pacote de sistema):
#   LLVM_MINGW   llvm-mingw extraido (x86_64-w64-mingw32-clang++)
#   APPIMAGE     AppImage limpo do port Linux
#   WIN_STAGE    pasta do zip Windows limpo (TrueLove.exe + DLLs)
#   PS3_PKGDIR   ps3/build/pkg do build PS3 (template sem jogo)
#   PS4_DIR      pasta ps4/ com eboot.bin, sce_sys, sce_module, assets
#   OPENORBIS_WIN  bin/windows do OpenOrbis (create-gp4, PkgTool.Core)
#   DIST_DIR     onde os tres arquivos nascem
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
VERSION="$(cat "$ROOT/VERSION")"
: "${LLVM_MINGW:?defina LLVM_MINGW}"
: "${APPIMAGE:?defina APPIMAGE}"
: "${WIN_STAGE:?defina WIN_STAGE}"
: "${PS3_PKGDIR:?defina PS3_PKGDIR}"
: "${PS4_DIR:?defina PS4_DIR}"
: "${OPENORBIS_WIN:?defina OPENORBIS_WIN}"
DIST_DIR="${DIST_DIR:-$ROOT/dist}"
mkdir -p "$DIST_DIR"
CXX="$LLVM_MINGW/bin/x86_64-w64-mingw32-clang++"
CXXFLAGS="-O2 -std=c++17 -static -Wall"

# 1. Instalador Linux: script + AppImage em base64 apos __PAYLOAD__.
LINUX_SH="$DIST_DIR/TrueLove-Linux-instalar.sh"
cp "$HERE/instalar-truelove-linux.sh" "$LINUX_SH"
base64 -w 76 "$APPIMAGE" >> "$LINUX_SH"
chmod +x "$LINUX_SH"
echo "1. $LINUX_SH"

# 2. Conversor pkg PS3/PS4.
CONVERSOR="$DIST_DIR/TrueLove-Converter-Pkg-PS3-PS4.exe"
"$CXX" $CXXFLAGS -o "$CONVERSOR" "$HERE/converter-pkg.cpp" \
  -lbcrypt -lshell32 -lole32
# Template PS4 sem jogo: so os arquivos do port.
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

# 3. Atualizador da engine Windows.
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
