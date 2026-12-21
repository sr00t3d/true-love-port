#!/bin/bash
# BENCH (test only): TrueLove PS4 in shadPS4, on the user's screen.
# Real hardware is in charge: this is not a console path.
# Do not open via shadPS4QtLauncher: it uses v0.21.0 without hiding
# the /dev/video20 virtual camera and the emulator spins at 99% CPU
# before mounting the data, with no game window appearing (proven).
# This path uses the system shadps4 (0.20.0), hides the video
# devices for this process only and uses an isolated, persistent
# HOME (emulator config and save live here, not in the game's Linux
# state). Game files: ~/Games/PS4/TrueLove-PS4/gamefiles
# (DATE/DATG/MRS/MIDI/EFF, with no SAVE/END accompanying).
set -u
GAME="$HOME/Games/PS4/TrueLove-PS4"
STATE="$HOME/.local/share/truelove-ps4"
LOG="$STATE/truelove-ps4.log"
mkdir -p "$STATE/home/.local/share" "$STATE/home/.config" "$STATE/home/.cache"
export HOME="$STATE/home"
export DISPLAY="${DISPLAY:-:0}"
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"
# Bring the game window to the front via KWin (Wayland: xdotool cannot reach it)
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
# Already running? Bring the window to the front instead of opening another.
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
