#!/bin/bash
set -euo pipefail
LAB=$HOME/labs/truelove_lab
cd "$LAB"
VER=$(cat linux_port/VERSION 2>/dev/null || echo 0.1.23)
echo "version=$VER"
# hashes before
sha256sum DATE DATG MRS MIDI EFF SAVE END T_LOVE95.EXE lang/pt-br/Datebr > /tmp/tl_hashes_before.txt
cat /tmp/tl_hashes_before.txt

PKG=linux_port/packaging/appimage
mkdir -p "$PKG"
cat > "$PKG/AppRun" <<'EOF'
#!/bin/sh
# TrueLove Linux port — AppRun
# Finds the game folder: explicit --game-dir, the folder next to
# the AppImage, or the current folder. No files, readable error.
HERE=$(dirname "$(readlink -f "$0")")
export LD_LIBRARY_PATH="$HERE/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
BIN="$HERE/usr/bin/truelove"
for a in "$@"; do
  case "$a" in
    --game-dir|--game-dir=*|--help|--version|-h)
      exec "$BIN" "$@" ;;
  esac
done
if [ -n "${APPIMAGE:-}" ]; then
  APPDIR_GAME=$(dirname "$(readlink -f "$APPIMAGE")")
  if [ -f "$APPDIR_GAME/DATE" ] && [ -f "$APPDIR_GAME/MRS" ]; then
    exec "$BIN" --game-dir "$APPDIR_GAME" "$@"
  fi
fi
if [ -f "./DATE" ] && [ -f "./MRS" ]; then
  exec "$BIN" "$@"
fi
echo "TrueLove: game files not found." >&2
echo "Place the AppImage in the same folder as the game files" >&2
echo "(DATE, DATG, MRS, MIDI, EFF, SAVE, END), or run:" >&2
echo "  ${APPIMAGE:-$0} --game-dir /path/to/the/game" >&2
echo "No game file ships inside the AppImage; use your own copy." >&2
exit 2
EOF
chmod +x "$PKG/AppRun"
cat > "$PKG/truelove.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=TrueLove
Comment=True Love Linux port (bring your own game files)
Exec=truelove
Icon=truelove
Categories=Game;
Terminal=false
EOF
# Icon: statically extracted from the user's T_LOVE95.EXE
# (extract_icon.py, without running the EXE). It is a game asset:
# it stays only in this local AppImage, out of the GitHub repo and
# the code tarball.
cp /tmp/truelove_extract_icon.py "$PKG/extract_icon.py"
rm -f "$PKG/make_icon.py"

APPDIR=/tmp/tl_appdir
rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/lib" \
  "$APPDIR/usr/share/applications" \
  "$APPDIR/usr/share/icons/hicolor/256x256/apps" \
  "$APPDIR/usr/share/doc/truelove"
cp linux_port/build/truelove "$APPDIR/usr/bin/truelove"
cp "$PKG/AppRun" "$APPDIR/AppRun"; chmod +x "$APPDIR/AppRun"
cp "$PKG/truelove.desktop" "$APPDIR/truelove.desktop"
cp "$PKG/truelove.desktop" "$APPDIR/usr/share/applications/truelove.desktop"
python3 "$LAB/$PKG/extract_icon.py" "$LAB/T_LOVE95.EXE" /tmp/truelove.png 256
cp /tmp/truelove.png "$APPDIR/truelove.png"
cp /tmp/truelove.png "$APPDIR/.DirIcon"
cp /tmp/truelove.png "$APPDIR/usr/share/icons/hicolor/256x256/apps/truelove.png"
cp github/truelove-linux-port/LICENSE github/truelove-linux-port/NOTICE \
   "$APPDIR/usr/share/doc/truelove/" 2>/dev/null || true
# Own PT-BR translation embedded (section 59): the selector finds it in ../share/truelove/lang/pt-br-propria
# relative to the binary. No game asset goes in with it.
mkdir -p "$APPDIR/usr/share/truelove/lang/pt-br-propria"
cp lang/pt-br-propria/Datebr \
   "$APPDIR/usr/share/truelove/lang/pt-br-propria/Datebr"
cp -r github/truelove-linux-port/THIRD_PARTY "$APPDIR/usr/share/doc/truelove/" 2>/dev/null || true

# Libraries: the port's dependencies, minus the host system/audio ones
EXCLUDE='linux-vdso|ld-linux|libc\.so|libm\.so|libmvec|libdl\.so|libpthread|librt\.so|libgcc_s|libpulse|libasound|libjack|libpipewire|libdbus|libsystemd|libxcb|libXau|libXdmcp|libasyncns|libportaudio|libSDL3'
ldd linux_port/build/truelove | awk '/=> \// {print $1, $3}' | while read -r soname path; do
  if echo "$soname" | grep -Eq "$EXCLUDE"; then echo "skip $soname"; continue; fi
  cp -L "$path" "$APPDIR/usr/lib/$soname"
  echo "bundled $soname"
done
ls -l "$APPDIR/usr/lib"

# official appimagetool already downloaded in /tmp with a recorded hash
TOOL=/tmp/tl_appimage_tool/appimagetool-x86_64.AppImage
chmod +x "$TOOL"
cd /tmp/tl_appimage_tool
if [ ! -d squashfs-root ]; then "$TOOL" --appimage-extract >/dev/null; fi
cd "$LAB"
OUT="dist/TrueLove-${VER}-x86_64.AppImage"
rm -f "$OUT"
ARCH=x86_64 /tmp/tl_appimage_tool/squashfs-root/AppRun "$APPDIR" "$OUT"
chmod +x "$OUT"
ls -l "$OUT"
sha256sum "$OUT" | tee "$OUT.sha256"
echo "=== manifest (unsquashfs) ==="
# squashfs offset: appimagetool prints it; use --appimage-offset if present
OFF=$("./$OUT" --appimage-offset 2>/dev/null || echo "")
echo "offset=$OFF"
if [ -n "$OFF" ]; then
  unsquashfs -o "$OFF" -l "$OUT" | tee /tmp/tl_appimage_manifest.txt
fi
sha256sum DATE DATG MRS MIDI EFF SAVE END T_LOVE95.EXE lang/pt-br/Datebr > /tmp/tl_hashes_after.txt
diff /tmp/tl_hashes_before.txt /tmp/tl_hashes_after.txt && echo HASHES_OK
echo BUILD_OK
