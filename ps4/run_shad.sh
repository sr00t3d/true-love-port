#!/bin/bash
# Prova headless no shadPS4: Xvfb proprio, HOME isolado, audio dummy.
set -u
LAB=$HOME/labs/truelove_lab
PORT=$LAB/ps4_port
GAME=$PORT/shad_game
CAP=$PORT/captures
mkdir -p "$GAME/sce_sys" "$GAME/sce_module" "$GAME/gamefiles" "$CAP"
cp "$PORT/eboot.bin" "$GAME/"
cp "$PORT/sce_sys/param.sfo" "$PORT/sce_sys/icon0.png" "$GAME/sce_sys/"
cp "$PORT"/sce_module/*.prx "$GAME/sce_module/"
for f in DATE DATG MRS MIDI EFF; do cp "$LAB/$f" "$GAME/gamefiles/$f"; done
ls -la "$GAME" "$GAME/gamefiles"

export HOME=/tmp/truelove_ps4_home
mkdir -p "$HOME/.local/share/shadPS4"
rm -rf "$HOME/.local/share/shadPS4"; mkdir -p "$HOME/.local/share/shadPS4"

DISP=:98
Xvfb $DISP -screen 0 1920x1080x24 > "$PORT/xvfb.log" 2>&1 &
XVFB_PID=$!
sleep 2
export DISPLAY=$DISP
export SDL_AUDIODRIVER=dummy
if [ "${VK_LVP:-0}" = "1" ]; then
  export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json
fi
echo "Xvfb pid $XVFB_PID display $DISP VK_LVP=${VK_LVP:-0}"
shadps4 -g "$GAME" > "$PORT/shad.log" 2>&1 &
SHAD_PID=$!
echo "shadPS4 pid $SHAD_PID"
sleep 4
xdotool mousemove 940 190 click 1 2>/dev/null && echo clique_do_nothing_enviado
for i in $(seq 1 14); do
  sleep 5
  if ! kill -0 $SHAD_PID 2>/dev/null; then
    echo "shadPS4 saiu apos $((i*5))s"
    break
  fi
  xdotool key F12 2>/dev/null; sleep 1
  import -window root "$CAP/cap_$(printf %02d $i)_$((i*5))s.png" 2>/dev/null \
    && echo "captura $i ($((i*5))s) ok" || echo "captura $i falhou"
done
kill $SHAD_PID 2>/dev/null
sleep 2
kill -9 $SHAD_PID 2>/dev/null
kill $XVFB_PID 2>/dev/null
sleep 1
kill -9 $XVFB_PID 2>/dev/null
echo "--- processos restantes ---"
pgrep -a shadps4 || echo "sem shadps4"
pgrep -a Xvfb || echo "sem Xvfb"
cp -r "$HOME/.local/share/shadPS4/screenshots" "$CAP/shad_screenshots" 2>/dev/null; ls -lhR "$CAP/shad_screenshots" 2>/dev/null
echo "RUN_DONE"
ls -lh "$CAP"
