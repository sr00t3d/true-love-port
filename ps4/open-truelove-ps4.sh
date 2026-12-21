#!/bin/bash
# BANCADA (so teste): TrueLove PS4 no shadPS4, tela do usuario.
# O fisico manda: isto nao e caminho do console.
# Nao abrir pelo shadPS4QtLauncher: ele usa a v0.21.0 sem esconder a
# camera virtual /dev/video20 e o emulador gira a 99% de CPU antes de
# montar os dados, sem a janela do jogo aparecer (provado).
# Este caminho usa o shadps4 do sistema (0.20.0), esconde os
# dispositivos de video so deste processo e usa HOME isolado e
# persistente (config e save do emulador ficam aqui, nao no estado
# Linux do jogo). Arquivos do jogo: ~/Games/PS4/TrueLove-PS4/gamefiles
# (DATE/DATG/MRS/MIDI/EFF, sem SAVE/END acompanhando).
set -u
GAME="$HOME/Games/PS4/TrueLove-PS4"
STATE="$HOME/.local/share/truelove-ps4"
LOG="$STATE/truelove-ps4.log"
mkdir -p "$STATE/home/.local/share" "$STATE/home/.config" "$STATE/home/.cache"
export HOME="$STATE/home"
export DISPLAY="${DISPLAY:-:0}"
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"
# Traz a janela do jogo para a frente pelo KWin (Wayland: xdotool nao alcanca)
activate_game() {
  cat > "$STATE/activate.js" <<'JS'
const wins = workspace.windowList ? workspace.windowList() : workspace.clientList();
for (const w of wins) {
    const s = (w.caption + " " + w.resourceClass + " " + w.resourceName).toLowerCase();
    if ((s.includes("shadps4") || s.includes("truelove")) && !s.includes("qtlauncher")) {
        w.minimized = false;
        workspace.activeWindow = w;
    }
}
JS
  local id
  id=$(qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.loadScript "$STATE/activate.js" "trueloveactivate$$-$RANDOM" 2>/dev/null) || return 0
  [ -n "$id" ] && qdbus6 org.kde.KWin "/Scripting/Script$id" org.kde.kwin.Script.run >/dev/null 2>&1 || true
}
# Ja rodando? Traz a janela para a frente em vez de abrir outra.
if pgrep -f "shadps4.*TrueLove-PS4" >/dev/null 2>&1; then
  activate_game
  exit 0
fi
BINDS=()
for v in /dev/video*; do
  [ -e "$v" ] && BINDS+=(--bind /dev/null "$v")
done
( sleep 3; activate_game; sleep 3; activate_game; sleep 4; activate_game ) &
exec bwrap --dev-bind / / "${BINDS[@]}" /usr/bin/shadps4 -g "$GAME" >>"$LOG" 2>&1
