#!/bin/bash
# Build cross do TrueLove para Windows x86_64 + zip limpo.
#
# Pre-requisitos em pasta do usuario (sem pacote de sistema):
#   llvm-mingw (ucrt, ubuntu x86_64) extraido, SDL2-devel mingw e
#   SDL2_mixer-devel mingw extraidos. Variaveis:
#     LLVM_MINGW   pasta do llvm-mingw
#     SDL2_DIR     pasta SDL2-X.Y.Z extraida (contem x86_64-w64-mingw32)
#     SDL2_MIXER_DIR pasta SDL2_mixer-X.Y.Z extraida
#     DIST_DIR     onde o zip nasce (padrao: ../dist do lab)
# Uso: LLVM_MINGW=... SDL2_DIR=... SDL2_MIXER_DIR=... \
#        windows/build-windows.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
VERSION="$(cat "$ROOT/VERSION")"
: "${LLVM_MINGW:?defina LLVM_MINGW}"
: "${SDL2_DIR:?defina SDL2_DIR}"
: "${SDL2_MIXER_DIR:?defina SDL2_MIXER_DIR}"
DIST_DIR="${DIST_DIR:-$ROOT/dist}"
BUILD="$HERE/build-windows"
STAGE="$HERE/stage/TrueLove-Windows-$VERSION-x86_64"

"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang++" --version | head -1
python3 "$HERE/gerar_icone.py" "$HERE/truelove.ico"

cmake -S "$HERE" -B "$BUILD" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$HERE/toolchain-llvm-mingw.cmake" \
  -DSDL2_PREFIX="$SDL2_DIR/x86_64-w64-mingw32" \
  -DSDL2_MIXER_PREFIX="$SDL2_MIXER_DIR/x86_64-w64-mingw32" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD" -j"$(nproc)"

# Zip limpo: exe + DLLs oficiais + traducao propria + README.
# Sem arquivos do jogo, sem SAVE/END, sem soundfont, sem SekaiVN.
rm -rf "$HERE/stage"
mkdir -p "$STAGE/lang/pt-br-propria" "$STAGE/gamefiles" "$DIST_DIR"
cp "$BUILD/TrueLove.exe" "$STAGE/"
cp "$SDL2_DIR/x86_64-w64-mingw32/bin/SDL2.dll" "$STAGE/"
cp "$SDL2_MIXER_DIR/x86_64-w64-mingw32/bin/SDL2_mixer.dll" "$STAGE/"
cp "$ROOT/lang/pt-br-propria/Datebr" "$STAGE/lang/pt-br-propria/"
cp "$HERE/README-jogar.txt" "$STAGE/README.txt"
cat > "$STAGE/gamefiles/COLOQUE-OS-ARQUIVOS-DO-JOGO-AQUI.txt" <<'EOF'
Copy your own legitimate game files into this folder:
DATE, DATG, MRS, MIDI, EFF
(English uses DATE, German uses DATG, Portuguese uses the
included translation.) Do not copy SAVE/END: the game creates
its own save in %APPDATA%\TrueLove on first run.

Copie para esta pasta os arquivos legitimos do seu jogo:
DATE, DATG, MRS, MIDI, EFF
(Ingles usa DATE, alemao usa DATG, portugues usa a traducao
incluida.) Nao copie SAVE/END: o jogo cria o proprio save em
%APPDATA%\TrueLove na primeira execucao.
EOF
# Licencas das DLLs redistribuidas.
mkdir -p "$STAGE/licenses"
for f in "$SDL2_DIR"/LICENSE* "$SDL2_DIR"/*/LICENSE*; do
  [ -f "$f" ] && cp "$f" "$STAGE/licenses/SDL2-LICENSE.txt" && break
done
for f in "$SDL2_MIXER_DIR"/LICENSE* "$SDL2_MIXER_DIR"/*/LICENSE*; do
  [ -f "$f" ] && cp "$f" "$STAGE/licenses/SDL2_mixer-LICENSE.txt" && break
done

ZIP="$DIST_DIR/TrueLove-Windows-$VERSION-x86_64.zip"
rm -f "$ZIP"
python3 - "$HERE/stage" "$ZIP" <<'PYEOF'
import os, sys, zipfile
stage, zippath = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(zippath, "w", zipfile.ZIP_DEFLATED) as z:
    for base, _dirs, files in os.walk(stage):
        for name in sorted(files):
            full = os.path.join(base, name)
            z.write(full, os.path.relpath(full, stage))
print(zippath)
PYEOF
sha256sum "$ZIP" "$STAGE/TrueLove.exe"
unzip -l "$ZIP" || python3 -m zipfile -l "$ZIP"
