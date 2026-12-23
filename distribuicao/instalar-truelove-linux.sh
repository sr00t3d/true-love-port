#!/bin/sh
# TrueLove — Linux port installer (version 0.1.38)
#
# Builds the playable TrueLove folder on your computer using the
# original files from YOUR copy of the game. No game files are
# included in this script: it only carries the new engine (AppImage)
# and the port author's own PT-BR translation.
#
# Usage:
#   ./instalar-truelove-linux.sh [game-folder] [destination-folder]
#   ./instalar-truelove-linux.sh --force [game-folder] [destination-folder]
#
# With no arguments, it asks for the folders (defaults: the current
# folder for the game and ~/TrueLove as the destination). It does not
# ask for a password, does not use sudo and does not touch your save
# (the save is created in ~/.local/share/truelove).
set -eu

VERSAO="0.1.38"
FORCE=0
if [ "${1:-}" = "--force" ]; then FORCE=1; shift; fi

# Expected original files: name size sha256
ESPERADOS="DATE 703776 a3527280c80273bebad60efd521ee5992809365f976d6cfc732ec79286ee64fa
DATG 743963 a0fd5588b73d74f6a7a737180d35b0bce43edf410ee74ca4af2be32848798c0f
MRS 5320677 3484c6e3a6b117278e3d69890685a87af29e667f8034505a5adf01261d2f2aa6
MIDI 1475466 88f2c0d990de44fe33e7a62eee4b63de732e386bfd24a30227308762e48a8928
EFF 681696 a4a9c14a511501a9fd120fc058806f80fe606688b7fd29af2a1ef7a756ea1400"

erro() { echo "ERROR: $*" >&2; exit 1; }

ORIGEM="${1:-}"
DESTINO="${2:-}"
if [ -z "$ORIGEM" ]; then
  printf 'Folder with the original game files [current folder]: '
  read -r ORIGEM || true
  [ -n "$ORIGEM" ] || ORIGEM="."
fi
if [ -z "$DESTINO" ]; then
  printf 'Folder where the new TrueLove will be built [%s/TrueLove]: ' "$HOME"
  read -r DESTINO || true
  [ -n "$DESTINO" ] || DESTINO="$HOME/TrueLove"
fi
[ -d "$ORIGEM" ] || erro "game folder does not exist: $ORIGEM"

echo "Checking the original files in: $ORIGEM"
FALTA=""
echo "$ESPERADOS" | while read -r nome tam hash; do
  f="$ORIGEM/$nome"
  if [ ! -f "$f" ]; then
    echo "  MISSING: $nome" >&2; echo "$nome" >> /tmp/.truelove-falta.$$
    continue
  fi
  real=$(stat -c %s "$f" 2>/dev/null || wc -c < "$f")
  if [ "$real" != "$tam" ]; then
    echo "  WRONG SIZE: $nome (expected $tam, found $real)" >&2
    echo "$nome" >> /tmp/.truelove-falta.$$
    continue
  fi
  if command -v sha256sum >/dev/null 2>&1; then
    h=$(sha256sum "$f" | cut -d' ' -f1)
    if [ "$h" != "$hash" ]; then
      echo "  WRONG CONTENT: $nome is not the expected file" >&2
      echo "$nome" >> /tmp/.truelove-falta.$$
      continue
    fi
  fi
  echo "  ok: $nome"
done
if [ -f /tmp/.truelove-falta.$$ ]; then
  rm -f /tmp/.truelove-falta.$$
  erro "game files are incomplete or do not match. Nothing was installed. Make sure the folder is your original copy of True Love (DATE, DATG, MRS, MIDI, EFF)."
fi

if [ -e "$DESTINO" ] && [ -n "$(ls -A "$DESTINO" 2>/dev/null)" ] && [ "$FORCE" != 1 ]; then
  erro "the destination folder already exists and is not empty: $DESTINO
Use another folder or run again with --force to update the engine
(your save in ~/.local/share/truelove is never touched)."
fi
mkdir -p "$DESTINO"

echo "Extracting the new engine to: $DESTINO"
APPIMAGE="$DESTINO/TrueLove-$VERSAO-x86_64.AppImage"
# The AppImage is embedded in base64 after the __PAYLOAD__ marker.
if command -v base64 >/dev/null 2>&1; then
  sed -n '/^__PAYLOAD__$/,$p' "$0" | tail -n +2 | base64 -d > "$APPIMAGE.tmp"
else
  python3 - "$0" "$APPIMAGE.tmp" <<'PYEOF'
import base64, sys
data = open(sys.argv[1], 'rb').read()
payload = data.split(b'\n__PAYLOAD__\n', 1)[1]
open(sys.argv[2], 'wb').write(base64.b64decode(payload))
PYEOF
fi
mv "$APPIMAGE.tmp" "$APPIMAGE"
chmod +x "$APPIMAGE"

echo "Copying your game files (the originals are not modified)..."
for nome in DATE DATG MRS MIDI EFF; do
  cp "$ORIGEM/$nome" "$DESTINO/$nome"
done

cat > "$DESTINO/jogar-truelove.sh" <<EOF
#!/bin/sh
# Opens the new TrueLove. The save is in ~/.local/share/truelove.
exec "$APPIMAGE" "\$@"
EOF
chmod +x "$DESTINO/jogar-truelove.sh"

# Shortcut in the applications menu (no sudo, just for your user).
APPS="$HOME/.local/share/applications"
mkdir -p "$APPS"
cat > "$APPS/truelove.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=TrueLove
Comment=True Love with the new engine (use your own copy of the game)
Exec=$APPIMAGE
Terminal=false
Categories=Game;
EOF

cat > "$DESTINO/LEIA-ME.txt" <<EOF
TrueLove $VERSAO — new engine built with the files from your copy of the game.

To play: open jogar-truelove.sh, the AppImage in this folder, or the
TrueLove shortcut in the applications menu.

Languages: at startup you choose English, Portuguese (BR) or
Deutsch. Portuguese uses the custom translation included in the engine.

Your save is created in ~/.local/share/truelove and is never included
in any package. The original DATE/DATG/MRS/MIDI/EFF files
stay exactly as you copied them; the engine never writes to them.
EOF

echo ""
echo "Done! TrueLove built in: $DESTINO"
echo "To play:  $DESTINO/jogar-truelove.sh"
echo "Or open the TrueLove shortcut in the applications menu."
exit 0
__PAYLOAD__
