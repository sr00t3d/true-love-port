#!/bin/bash
# BENCH (test only): runs the PS4 port in headless shadPS4, own
# Xvfb, isolated HOME, host dummy audio, autopilot.
# Real hardware is in charge: nothing here is a console path.
# Usage: ./run_vm.sh en|pt|bj [timeout_s]
set -u
ROUTE=${1:-en}
TIMEOUT=${2:-300}
LAB=$HOME/labs/truelove_lab
PORT=$LAB/ps4_port
GAME=$PORT/shad_game_vm
rm -rf "$GAME"
mkdir -p "$GAME/sce_sys/about" "$GAME/sce_module" "$GAME/gamefiles" "$GAME/assets/misc"
cp "$PORT/eboot.bin" "$GAME/"
cp "$PORT/sce_sys/param.sfo" "$PORT/sce_sys/icon0.png" "$GAME/sce_sys/"
cp "$PORT/sce_sys/about/right.sprx" "$GAME/sce_sys/about/"
cp "$PORT"/sce_module/*.prx "$GAME/sce_module/"
cp "$PORT/assets/misc/Datebr" "$GAME/assets/misc/"
for f in DATE DATG MRS MIDI EFF; do cp "$LAB/$f" "$GAME/gamefiles/$f"; done  # no SAVE/END: the save does not accompany
printf '%s\n' "$ROUTE" > "$GAME/gamefiles/autopilot.txt"
echo "route=$ROUTE game=$GAME"
ls -la "$GAME/gamefiles"

export HOME=/tmp/truelove_ps4_home_vm
rm -rf "$HOME/.local/share/shadPS4"
mkdir -p "$HOME/.local/share/shadPS4"
DISP=:97
Xvfb $DISP -screen 0 1600x900x24 > "$PORT/xvfb_vm_$ROUTE.log" 2>&1 &
XVFB_PID=$!
sleep 2
export DISPLAY=$DISP
export SDL_AUDIODRIVER=dummy
export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json
shadps4 -g "$GAME" > "$PORT/shad_vm_$ROUTE.log" 2>&1 &
SHAD_PID=$!
echo "shadPS4 pid $SHAD_PID Xvfb $XVFB_PID"
sleep 4
xdotool mousemove 940 190 click 1 2>/dev/null && echo do_nothing_click_sent
START=$(date +%s)
DONE=0
while :; do
  sleep 5
  NOW=$(date +%s)
  if grep -aq "AUTOPILOT_DONE" "$PORT/shad_vm_$ROUTE.log"; then DONE=1; break; fi
  if ! kill -0 $SHAD_PID 2>/dev/null; then echo "shadPS4 exited on its own"; break; fi
  if [ $((NOW-START)) -ge $TIMEOUT ]; then echo "timeout ${TIMEOUT}s"; break; fi
done
sleep 2
import -window root "$PORT/captures_vm_${ROUTE}_tela.png" 2>/dev/null && echo "screen capture ok"
kill $SHAD_PID 2>/dev/null; sleep 2; kill -9 $SHAD_PID 2>/dev/null
kill $XVFB_PID 2>/dev/null; sleep 1; kill -9 $XVFB_PID 2>/dev/null
echo "--- remaining processes ---"
pgrep -a shadps4 || echo "no shadps4"
pgrep -a Xvfb || echo "no Xvfb"
echo "--- autopilot/captures ---"
grep -a "AUTOPILOT\|CAPTURE\|LANGUAGE\|BGM\|SAVE slot\|END ok" "$PORT/shad_vm_$ROUTE.log" | sed 's/\x1b\[[0-9;]*m//g' | tail -80
echo "--- writable state ---"
STATE_SRC="$HOME/.local/share/shadPS4/data/truelove/save"
[ -d "$GAME/save" ] && STATE_SRC="$GAME/save"
rm -rf "$PORT/state_$ROUTE"
cp -r "$STATE_SRC" "$PORT/state_$ROUTE" 2>/dev/null
find "$PORT/state_$ROUTE" -type f 2>/dev/null | head -40
ls -la "$PORT/state_$ROUTE" "$PORT/state_$ROUTE/captures" 2>/dev/null
sha256sum "$PORT/state_$ROUTE/SAVE" "$PORT/state_$ROUTE/END" 2>/dev/null
echo "RUN_DONE route=$ROUTE done=$DONE elapsed=$(( $(date +%s) - START ))s"
