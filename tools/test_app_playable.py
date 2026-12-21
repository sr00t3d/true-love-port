#!/usr/bin/env python3
"""Playable app (Phase J): headless `truelove` binary.

SDL dummy + injected events (1280x800 window, scale 2), player state
in a temporary directory. Cases:
  a) MAIN -> TITLE boot, title capture, state seeded by copy
  b) CONTINUE on the title -> date list -> slot 2 -> confirm ->
     MENU item 0 -> 930 -> MAYUMI -> ENDING -> TITLE; originals
     intact, state copy changed (autosave slots 7/8)
  c) agenda from slot 0 (--load-slot 0): options collected and
     region 1 confirmed
  d) missing file: readable error, exit 2, no crash
  e) selectable DATG: boot to the title with --script DATG
  f) existing state is never overwritten by startup

Usage: python3 tools/test_app_playable.py
"""
import glob
import hashlib
import os
import subprocess
import sys
import struct
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
LAB = os.path.join(ROOT, "..")

GAME_FILES = [os.path.join(LAB, n) for n in ("DATE", "DATG", "MRS", "MIDI", "EFF", "SAVE", "END")]
def skip_without_game():
    """The distribution package ships no game files: cases that need
    them skip with an explicit warning (they never count as passed)."""
    if all(os.path.exists(p) for p in GAME_FILES):
        return False
    print("SKIP cases with game files (missing; provide them in the "
          "parent folder or run in the lab)")
    return True
BIN = os.path.join(ROOT, "build", "truelove")


def sha(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def run_app(state, events, extra=(), game_dir=LAB):
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as f:
        f.write(events)
        ev = f.name
    cap = os.path.join(state, "cap")
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    p = subprocess.run(
        [BIN, "--game-dir", game_dir, "--state-dir", state,
         "--events", ev, "--capture-prefix", cap] + list(extra),
        capture_output=True, text=True, timeout=300, env=env)
    os.unlink(ev)
    return p.returncode, p.stdout + p.stderr, sorted(glob.glob(cap + "*.png"))


def white_pixels_top_left(path, w=240, h=176):
    """Pure white pixels in the corner where the CDPLAY2 atlas leaked.
    Port PNG: RGB 640x400, none filter, zlib stored."""
    with open(path, "rb") as f:
        data = f.read()
    idat, i = b"", 8
    while i < len(data):
        n = struct.unpack(">I", data[i:i + 4])[0]
        if data[i + 4:i + 8] == b"IDAT":
            idat += data[i + 8:i + 8 + n]
        i += 12 + n
    raw = zlib.decompress(idat)
    stride = 1 + 640 * 3
    return sum(1 for y in range(h) for x in range(w)
               if raw[y * stride + 1 + x * 3:
                      y * stride + 4 + x * 3] == b"\xff\xff\xff")


def png_rgb(path):
    with open(path, "rb") as f:
        data = f.read()
    idat, i = b"", 8
    while i < len(data):
        n = struct.unpack(">I", data[i:i + 4])[0]
        if data[i + 4:i + 8] == b"IDAT":
            idat += data[i + 8:i + 8 + n]
        i += 12 + n
    return zlib.decompress(idat)


def white_pixels_box(path, x0, y0, x1, y1):
    raw = png_rgb(path)
    stride = 1 + 640 * 3
    return sum(1 for y in range(y0, y1) for x in range(x0, x1)
               if raw[y * stride + 1 + x * 3:
                      y * stride + 4 + x * 3] == b"\xff\xff\xff")


def black_pixels_box(path, x0, y0, x1, y1):
    raw = png_rgb(path)
    stride = 1 + 640 * 3
    return sum(1 for y in range(y0, y1) for x in range(x0, x1)
               if raw[y * stride + 1 + x * 3:
                      y * stride + 4 + x * 3] == b"\x00\x00\x00")


def diff_pixels_box(path_a, path_b, x0, y0, x1, y1):
    a, b = png_rgb(path_a), png_rgb(path_b)
    stride = 1 + 640 * 3
    return sum(1 for y in range(y0, y1) for x in range(x0, x1)
               if a[y * stride + 1 + x * 3:y * stride + 4 + x * 3] !=
                  b[y * stride + 1 + x * 3:y * stride + 4 + x * 3])


def captures_at_pc(out, caps, pc):
    by_name = {os.path.basename(c): c for c in caps}
    found = []
    for line in out.splitlines():
        if "RENDER_CAPTURE" in line and ("pc=" + pc) in line:
            for name, path in by_name.items():
                if name in line:
                    found.append(path)
    return found


def mean_room(path):
    """Mean color of the room scene (without the status panel x>=512
    or the dialogue box y>=296), for the night tone (section 60)."""
    raw = png_rgb(path)
    stride = 1 + 640 * 3
    sr = sg = sb = n = 0
    for y in range(8, 296):
        row = y * stride + 1
        for x in range(8, 512):
            o = row + x * 3
            sr += raw[o]; sg += raw[o + 1]; sb += raw[o + 2]; n += 1
    return sr / n, sg / n, sb / n


def capture_after_text(out, caps, marker):
    by_name = {os.path.basename(c): c for c in caps}
    seen = False
    for line in out.splitlines():
        if marker in line:
            seen = True
        elif seen and "RENDER_CAPTURE" in line:
            for name, path in by_name.items():
                if name in line:
                    return path
    return None


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-30:]))
    return cond


def main():
    if skip_without_game():
        return 77
    if not os.path.exists(BIN):
        print("not found (build without SDL2?):", BIN)
        return 1
    results = []
    orig_save, orig_end = sha(os.path.join(LAB, "SAVE")), sha(os.path.join(LAB, "END"))

    with tempfile.TemporaryDirectory() as td:
        # a) boot to the title
        state = os.path.join(td, "a")
        rc, out, caps = run_app(state, "window 1280 800\nclick 640 700\nquit\n")
        results.append(check(
            "a) boot MAIN->TITLE with capture and seeded state",
            rc == 0 and "member=TITLE" in out and len(caps) >= 1
            and os.path.exists(os.path.join(state, "SAVE"))
            and "copiado" in out, out))

        # b) CONTINUE -> slot 2 -> playable room/agenda
        state = os.path.join(td, "b")
        events = ("window 1280 800\n"
                  "click 640 376\n"    # TITLE CONTINUE (320,188)
                  "click 400 280\n"    # list: slot 2 (200,140)
                  "click 544 224\n"    # confirm load (272,112)
                  "click 640 700\n"    # advances dialogue
                  "click 544 224\n"
                  "click 640 700\n"    # dialogue -> MENU room
                  "click 544 224\n"    # MENU item 0 -> agenda
                  "move 256 448\n"     # agenda region 5 (128,224)
                  "click 256 448\n"
                  "click 640 700\nclick 640 700\n")
        rc, out, caps = run_app(state, events)
        state_save = os.path.join(state, "SAVE")
        results.append(check(
            "b) CONTINUE slot 2 -> room -> agenda -> SD scene",
            rc == 0 and any("MENU" in c for c in caps)
            and any("SD" in c for c in caps)
            and sha(state_save) != orig_save, out))

        # b2) direct slot 2 load: full chain to ENDING/TITLE.
        # Each dialogue line is one click (0xa6); counts between
        # polls measured in the chain trace (32/12/4/20 — §53: speech
        # in two lines, no page continuations in this chain).
        state = os.path.join(td, "b2")
        clicks = ([(544, 224)] + [(640, 700)] * 32 + [(368, 736)]
                  + [(640, 700)] * 12 + [(176, 176)] + [(640, 700)] * 4
                  + [(368, 704)] + [(640, 700)] * 20)
        events = "window 1280 800\n" + "".join(
            "click %d %d\n" % c for c in clicks)
        rc, out, caps = run_app(state, events, extra=["--load-slot", "2"])
        results.append(check(
            "b2) slot 2 -> 930 -> MAYUMI -> ENDING -> TITLE in the app",
            rc == 0 and "member=TITLE" in out
            and any("ENDING" in c for c in caps)
            and any("MAYUMI" in c for c in caps)
            # Async BGM (§30): M004 starts rendering in the
            # background and is cancelled by the fast switch; M011 (last)
            # presents the loop without freezing the host.
            and "name=M004" in out  # render_start or loop, depending on timing
            and "music_loop name=M011" in out
            and "async=1" in out, out))

        # c) agenda slot 0
        state = os.path.join(td, "c")
        rc, out, caps = run_app(
            state,
            "window 1280 800\nclick 544 224\nmove 256 192\nclick 256 192\n",
            extra=["--load-slot", "0"])
        results.append(check(
            "c) slot 0 agenda with options and confirmation",
            rc == 0 and "please_establish_todays_schedule" in out
            and "poll_confirm" in out and "var230=1" in out, out))

        # d) missing file
        state = os.path.join(td, "d")
        rc, out, _ = run_app(state, "quit\n", game_dir=td)
        results.append(check(
            "d) missing file: readable error exit 2",
            rc == 2 and "not found" in out, out))

        # e) DATG
        state = os.path.join(td, "e")
        rc, out, caps = run_app(state, "window 1280 800\nclick 640 700\nquit\n",
                                extra=["--script", "DATG"])
        results.append(check(
            "e) selectable DATG, boot to the title",
            rc == 0 and "member=TITLE" in out and len(caps) >= 1, out))

        # f) existing state kept
        state = os.path.join(td, "f")
        os.makedirs(state)
        marker = os.path.join(state, "SAVE")
        with open(os.path.join(LAB, "SAVE"), "rb") as f:
            data = bytearray(f.read())
        data[0] ^= 0xFF
        with open(marker, "wb") as f:
            f.write(data)
        before = sha(marker)
        rc, out, _ = run_app(state, "window 1280 800\nquit\n")
        results.append(check(
            "f) existing state never overwritten at startup",
            "already exists, kept" in out, out))

        # g) regression: real moves accumulated in the queue
        # navigated on their own (QUIT -> confirmation -> FF) after a
        # click on the title. Movement only updates position; a click
        # opens the menu and waits; a click outside keeps it alive;
        # deliberate QUIT + confirmation closes.
        moves = "".join("move %d %d\n" % xy for xy in
                        [(748, 470), (746, 470), (742, 468), (738, 466),
                         (734, 462), (724, 453), (714, 446), (700, 438),
                         (690, 433), (683, 429), (676, 421), (676, 420)])
        state = os.path.join(td, "g")
        rc, out, caps = run_app(
            state, "window 1280 800\n" + moves +
            "click 676 420\nclick 200 200\nquit\n")
        results.append(check(
            "g) click on the title opens the menu, outside keeps it alive (no FF)",
            rc == 0 and "FF ends" not in out
            and "member=TITLE" in out and "state=quit" in out, out))
        state = os.path.join(td, "g2")
        rc, out, caps = run_app(
            state, "window 1280 800\n" + moves +
            "click 676 420\nclick 746 470\nclick 600 420\n")
        results.append(check(
            "g2) deliberate QUIT + confirmation closes",
            rc == 0 and "FF ends" in out, out))

        # h) regression (name screen): clicking the letters did
        # not show the name — VAR[247] holds ' P' (0x2050) and the
        # render required a printable word; and synthetic hover +
        # click in the state 5 poll selected the letter twice.
        # Name PERCIO by clicks, each letter once, FINISH advances.
        state = os.path.join(td, "h")
        letters = [(734, 238), (382, 238), (798, 238), (318, 238),
                   (510, 238), (702, 238)]  # P E R C I O (window x2)
        events = ("window 1280 800\nclick 640 700\nclick 640 700\n"
                  "click 640 344\n"  # START -> DECIDE YOUR NAME
                  + "".join("move %d %d\nclick %d %d\n" % (x, y, x, y)
                            for x, y in letters)
                  + "click 830 494\nquit\n")  # FINISH
        rc, out, caps = run_app(state, events)
        drawn = [ln for ln in out.splitlines()
                 if "RENDER text phone=0" in ln and "xy=2" in ln]
        results.append(check(
            "h) name PERCIO by clicks enters once and FINISH advances",
            rc == 0
            and all(("text=" + c) in out for c in "PERCIO")
            and "xy=232,86 speaker=-1 protagonist=0 text=P" in out
            and "xy=272,86 speaker=-1 protagonist=0 text=O" in out
            and "xy=280,86" not in out
            and len(caps) >= 4, out))
        # h2) GO BACK erases the last letter (does not return to the title);
        # a click outside the grid picks no letter and does not close.
        state = os.path.join(td, "h2")
        rc, out, caps = run_app(
            state,
            "window 1280 800\nclick 640 700\nclick 640 700\n"
            "click 640 344\nclick 200 200\nclick 734 238\n"
            "click 702 494\nquit\n")  # outside, P, GO BACK (erases)
        results.append(check(
            "h2) click outside picks nothing, GO BACK erases the letter",
            rc == 0 and "text=P" in out and "FF ends" not in out
            and "rect=232,88,16,16" in out
            and "member=TITLE" in out and "state=quit" in out, out))

        # i) regression (name screen): erasing with GO BACK
        # painted a green background (color=5 rect without a global
        # palette) and input seemed dead after focus_lost; lowercase
        # 'i' did not draw (glyph sampling skipped the stroke).
        # PER, erase everything, lose focus, click unpauses and type
        # again with lowercase 'i', FINISH advances.
        state = os.path.join(td, "i")
        events = ("window 1280 800\nclick 640 700\nclick 640 700\n"
                  "click 640 344\n"  # START
                  + "".join("move %d %d\nclick %d %d\n" % (x, y, x, y)
                            for x, y in [(734, 238), (382, 238),
                                         (798, 238)])  # P E R
                  + "click 702 494\nclick 702 494\nclick 702 494\n"
                  "focus lost\n"
                  "click 734 238\n"   # P (unpauses and selects)
                  "click 510 334\n"   # lowercase i
                  "click 830 494\nquit\n")  # FINISH
        rc, out, caps = run_app(state, events)
        results.append(check(
            "i) erase everything, focus lost, type again with 'i'",
            rc == 0 and "why=click_regains_focus" in out
            and out.count("rect=232,88,16,16") >= 1
            and "xy=232,86 speaker=-1 protagonist=0 text=P" in out
            and "xy=240,86 speaker=-1 protagonist=0 text=i" in out
            and "Choose_the_main_character" in out
            and "FF ends" not in out, out))

        # j) regression (name in dialogue): body
        # FF "my name is " 00 + 0x0c VAR[141..148] + FF ". I am..."
        # — the render stopped at the segment's 0x00 and erased the name.
        # With font D the tail overflows the page: the advance click
        # shows the continuation before advancing the VM.
        state = os.path.join(td, "j")
        letters = [(734, 238), (382, 334), (798, 334), (318, 334),
                   (510, 334), (702, 334)]  # Percio (window x2)
        events = ("window 1280 800\nclick 640 700\nclick 640 700\n"
                  "click 640 344\n"  # START
                  + "".join("move %d %d\nclick %d %d\n" % (x, y, x, y)
                            for x, y in letters)
                  + "click 830 494\n"   # FINISH
                  "click 720 670\n"     # Normal
                  + "click 640 700\n" * 14 + "quit\n")
        rc, out, caps = run_app(state, events)
        results.append(check(
            "j) opening shows the name and the page continuation",
            rc == 0 and "text=my_name_is_Percio._I_am_an_ordinary" in out
            and "winctx_page_continue" in out
            and "this_town" in out
            # black dialogue box with white text on the first
            # page: filling the 0x03 clear with the configured color
            # (15 = white) left white on white (section 46)
            and any(black_pixels_box(c, 24, 330, 504, 390) > 20000
                    and white_pixels_box(c, 24, 330, 504, 390) > 300
                    for c in caps if "MAIN" in c)
            and "FF ends" not in out, out))

        # k) regression (agenda with no options when returning
        # from the menu/BELONGINGS): SYSVAR1 bit 251 "options already
        # drawn" made the TODAY'S ACTION return skip the redraw.
        # Slot 0: agenda -> right click opens the panel -> BELONGINGS
        # -> advances -> TODAY'S ACTION; options redrawn (2 logs per
        # draw: render + choice) and the agenda poll back.
        state = os.path.join(td, "k")
        events = ("window 1280 800\n"
                  "click 544 224\n"    # TODAY'S ACTION -> agenda
                  "rclick 640 400\n"   # opens the menu panel
                  "click 550 258\n"    # BELONGINGS
                  "click 640 700\nclick 640 700\nclick 640 700\n"
                  "click 550 214\n"    # TODAY'S ACTION (return)
                  "quit\n")
        rc, out, caps = run_app(state, events, extra=("--load-slot", "0"))
        results.append(check(
            "k) agenda->menu->BELONGINGS->back keeps options",
            rc == 0 and "holding_the_following_items" in out
            and out.count("text=ART_LEARNING") >= 4
            and out.count("text=PLEASURE") >= 4
            and out.count("please_establish_todays_schedule") >= 2
            and "pc=0x193b" in out, out))


        # l) regression (MUSIC ROOM with a white rectangle /
        # loose CDPLAY2 atlas): the sub 0x16 effect copies surface 2
        # (CDPLAY1+digits) to 0, but the port ignored b3 and copied
        # from staging, where the atlas was. MUSIC ROOM -> play (M001)
        # -> next track (M002) -> eject back to the title (M011);
        # frame without atlas white.
        state = os.path.join(td, "l")
        events = ("window 1280 800\n"
                  "click 640 700\n"    # opens the title menu
                  "click 640 446\nclick 640 446\n"  # MUSIC ROOM
                  "click 816 200\n"    # play -> M001
                  "click 968 232\n"    # next -> M002
                  "click 712 312\n"    # eject -> title
                  "quit\n")
        rc, out, caps = run_app(state, events)
        results.append(check(
            "l) MUSIC ROOM without white atlas, play/switch/eject",
            rc == 0 and "group_copy sub=22 b2=0 b3=2 b4=0" in out
            and "midi_load name=M001.MID" in out
            and "midi_load name=M002.MID" in out
            and "text=Theme_of" in out
            and len(captures_at_pc(out, caps, "0x3c1c")) >= 1
            and white_pixels_top_left(
                captures_at_pc(out, caps, "0x3c1c")[0]) < 3000, out))

        # m) CG ROOM through the same surface path (chain
        # 0->1->2->3->4->0): character list without a loose atlas.
        state = os.path.join(td, "m")
        events = ("window 1280 800\n"
                  "click 640 700\n"
                  "click 640 410\nclick 640 410\n"  # CG ROOM
                  "quit\n")
        rc, out, caps = run_app(state, events)
        results.append(check(
            "m) CG ROOM list without a loose atlas",
            rc == 0 and "b3=4 b4=0" in out
            and "Click_onto_the_character" in out
            and len(caps) >= 3, out))

        # n) regression (CG ROOM AUTO Mikae): duplicated/shifted
        # portrait and overlapping text. Causes: mini-ISA 0x03 did not
        # clear the phone box; FX render pass 0x39 did not disable the
        # record (the tick kept painting the slice over the list); the
        # VM did not freeze on the pending async opcode (AUTO crossed
        # the images in one frame). Full AUTO with a wall-clock wait,
        # return to the list and reselection.
        state = os.path.join(td, "n")
        events = ("window 1280 800\n"
                  "click 640 700\nclick 640 410\nclick 640 410\n"
                  "move 300 60\nclick 300 60\n"      # Mikae
                  "move 880 464\n"
                  "click 880 464\n"  # mode page continuation
                  "click 880 464\n"  # poll MANUAL/AUTO
                  "click 880 464\n"  # AUTO
                  "wait 90000\n"
                  "move 300 60\nclick 300 60\n"      # reselects
                  "quit\n")
        rc, out, caps = run_app(state, events)
        list_caps = captures_at_pc(out, caps, "0x639b")
        mode_caps = captures_at_pc(out, caps, "0x6846")
        results.append(check(
            "n) CG ROOM AUTO Mikae without duplication/overlap",
            rc == 0 and "winctx_clear op=3" in out
            and "records_disabled=" in out
            and out.count("TICK completes op=0x83") >= 10
            and "sprite name=AG100M" in out
            and len(list_caps) >= 2 and len(mode_caps) >= 2
            and white_pixels_box(mode_caps[0], 24, 330, 504, 390) < 3600
            and diff_pixels_box(list_caps[0], list_caps[-1],
                                336, 32, 384, 168) < 100
            and diff_pixels_box(mode_caps[0], mode_caps[-1],
                                336, 32, 384, 168) < 100, out))

        # o) MANUAL Mikae advances image by image and returns to the list;
        # the mode page tail does not leak into the slideshow.
        state = os.path.join(td, "o")
        events = ("window 1280 800\n"
                  "click 640 700\nclick 640 410\nclick 640 410\n"
                  "move 300 60\nclick 300 60\n"
                  "move 880 392\n"
                  "click 880 392\nclick 880 392\nclick 880 392\n"
                  + "click 640 400\n" * 15
                  + "wait 8000\nquit\n")
        rc, out, caps = run_app(state, events)
        list_caps = captures_at_pc(out, caps, "0x639b")
        results.append(check(
            "o) CG ROOM MANUAL Mikae advances and returns to the list",
            rc == 0 and "sprite name=MG030" in out
            and "sprite name=MG020" in out
            and "sprite name=AG100M" in out
            and out.count("displays_CG_every_3_second") == 1
            and len(list_caps) >= 2
            and diff_pixels_box(list_caps[0], list_caps[-1],
                                336, 32, 384, 168) < 100, out))

        # p) another character (Remi) MANUAL + return to the title
        # by right click from the list.
        state = os.path.join(td, "p")
        events = ("window 1280 800\n"
                  "click 640 700\nclick 640 410\nclick 640 410\n"
                  "move 300 108\nclick 300 108\n"    # Remi
                  "move 880 392\n"
                  "click 880 392\nclick 880 392\nclick 880 392\n"
                  "click 640 400\nclick 640 400\nquit\n")
        rc, out, caps = run_app(state, events)
        results.append(check(
            "p) CG ROOM Remi MANUAL advances images",
            rc == 0 and "sprite name=MG040" in out
            and "sprite name=BG010M" in out
            and "winctx_clear op=3" in out, out))
        state = os.path.join(td, "p2")
        rc, out, caps = run_app(
            state,
            "window 1280 800\nclick 640 700\nclick 640 410\n"
            "click 640 410\nrclick 640 400\nquit\n")
        results.append(check(
            "p2) CG ROOM right click returns to the title",
            rc == 0 and len(captures_at_pc(out, caps, "0x566")) >= 2,
            out))

        # q) regression ("dancing" face in the CG):
        # the FX LUT is an 8 px cell (AG020A v=0/10/20 -> frames at
        # x=0/80/160) and the delay is the next byte (60/4/4/4/120...).
        # Treating v as pixel/delay shifted the slice 10/20 px with
        # delays 10/20/rand. MANUAL at the college gates for 7 s:
        # delays only 4/60/120, late base identical to the settled one
        # and the blink differs only in the eyes (before: thousands of pixels).
        state = os.path.join(td, "q")
        events = ("window 1280 800\n"
                  "click 640 700\nclick 640 410\nclick 640 410\n"
                  "move 300 60\nclick 300 60\n"
                  "move 880 392\n"
                  "click 880 392\nclick 880 392\nclick 880 392\n"
                  "wait 7000\nquit\n")
        rc, out, caps = run_app(state, events)
        by_name = {os.path.basename(c): c for c in caps}
        delays, step_caps, last_step = [], {}, None
        for line in out.splitlines():
            if "TICK fx_record" in line:
                parts = dict(kv.split("=", 1) for kv in line.split()
                             if "=" in kv)
                last_step = int(parts["step"])
                delays.append(int(parts["delay"]))
            elif "RENDER_CAPTURE" in line and "pc=0x3b36" in line:
                for name, path in by_name.items():
                    if name in line and last_step is not None:
                        step_caps.setdefault(last_step, []).append(path)
        base_caps = step_caps.get(4, [])
        blink_caps = step_caps.get(7, [])
        results.append(check(
            "q) CG MANUAL college gates stable face (FX blink)",
            rc == 0 and "fx_load name=AG020A" in out
            and "_college_gates__" in out
            and delays and set(delays) <= {4, 60, 120}
            and 120 in delays and 60 in delays
            and len(base_caps) >= 2 and blink_caps
            and diff_pixels_box(base_caps[0], base_caps[-1],
                                336, 48, 416, 112) == 0
            and diff_pixels_box(base_caps[0], blink_caps[-1],
                                336, 48, 416, 112) < 300
            # FX slice index 0 is a black outline: skipping alpha 0
            # left 132 px of eyelid over the eye on reopening
            # (785 black vs 917 in the raw AG020A frame).
            and black_pixels_box(base_caps[-1], 336, 48, 416, 112) >= 900,
            out))

        # r) PT-BR language (section 46): user-translated DATE
        # referenced by --language/--translation-dir, without touching
        # the original. Synthetic fixture: a copy of DATE with one
        # Latin-1 byte (a with tilde) in the opening text; the real
        # translation (third-party) is in neither the package nor the
        # test. Readable errors for an empty folder and for a file
        # identical to the original.
        trad = os.path.join(td, "trad")
        os.makedirs(trad)
        with open(os.path.join(LAB, "DATE"), "rb") as f:
            data = bytearray(f.read())
        pos = data.find(b"rainy")
        assert pos > 0
        data[pos + 1] = 0xE3  # a with tilde in Latin-1
        with open(os.path.join(trad, "Datebr"), "wb") as f:
            f.write(data)
        state = os.path.join(td, "r")
        letters = [(734, 238), (382, 334), (798, 334), (318, 334),
                   (510, 334), (702, 334)]  # Percio
        events = ("window 1280 800\nclick 640 700\nclick 640 700\n"
                  "click 640 344\n"
                  + "".join("move %d %d\nclick %d %d\n" % (x, y, x, y)
                            for x, y in letters)
                  + "click 830 494\nclick 720 670\n"
                  + "click 640 700\n" * 4 + "quit\n")
        rc, out, caps = run_app(
            state, events,
            extra=["--language", "pt-br", "--translation-dir", trad])
        results.append(check(
            "r) PT-BR via --translation-dir with Latin-1 accent",
            rc == 0 and "language: pt-br" in out
            and "text=the_r\\xe3iny_season" in out
            and any(black_pixels_box(c, 24, 330, 504, 390) > 20000
                    and white_pixels_box(c, 24, 330, 504, 390) > 300
                    for c in caps if "MAIN" in c), out))
        vazio = os.path.join(td, "vazio")
        os.makedirs(vazio)
        rc, out, _ = run_app(
            os.path.join(td, "r2"), "quit\n",
            extra=["--language", "pt-br", "--translation-dir", vazio])
        results.append(check(
            "r2) PT-BR without translation: readable error exit 2",
            rc == 2 and "not found" in out, out))
        rc, out, _ = run_app(
            os.path.join(td, "r3"), "quit\n",
            extra=["--language", "pt-br", "--translation-dir", LAB])
        results.append(check(
            "r3) PT-BR pointing at the original: readable error exit 2",
            rc == 2 and "identical to the original DATE" in out, out))


        # s) language selector (section 47): lang/pt-br/Datebr
        # arranged in a synthetic game folder (symlinks to the
        # originals + synthetic translation), choice by click and
        # keyboard, memory of the last choice, en/de, CLI skips it.
        jogo = os.path.join(td, "jogo")
        os.makedirs(os.path.join(jogo, "lang", "pt-br"))
        for nome in ("DATE", "DATG", "MRS", "MIDI", "EFF",
                     "SAVE", "END"):
            os.symlink(os.path.join(LAB, nome),
                       os.path.join(jogo, nome))
        with open(os.path.join(jogo, "lang", "pt-br", "Datebr"),
                  "wb") as f:
            f.write(data)
        st = os.path.join(td, "s")
        rc, out, caps = run_app(
            st, "window 1280 800\nclick 640 448\nquit\n",
            extra=["--selector"], game_dir=jogo)
        results.append(check(
            "s) selector click PT-BR via lang/pt-br/Datebr",
            rc == 0 and "LANGUAGE_SELECTOR options=en,pt-br,de" in out
            and "LANGUAGE_SELECTED code=pt-br" in out
            and "lang/pt-br/Datebr" in out
            and any(c.endswith("_selector.png") for c in caps)
            and open(os.path.join(st, "language.txt")).read().strip()
                == "pt-br", out))
        rc, out, _ = run_app(
            st, "window 1280 800\nkey enter\nquit\n",
            extra=["--selector"], game_dir=jogo)
        results.append(check(
            "s2) selector remembers PT-BR (Enter confirms)",
            rc == 0 and "selected=pt-br" in out
            and "LANGUAGE_SELECTED code=pt-br" in out, out))
        rc, out, _ = run_app(
            os.path.join(td, "s3"),
            "window 1280 800\nkey down\nkey down\nkey enter\nquit\n",
            extra=["--selector"], game_dir=jogo)
        results.append(check(
            "s3) selector keyboard arrows to Deutsch",
            rc == 0 and "LANGUAGE_SELECTED code=de" in out, out))
        rc, out, _ = run_app(
            os.path.join(td, "s4"),
            "window 1280 800\nclick 640 340\nquit\n",
            extra=["--selector"], game_dir=jogo)
        results.append(check(
            "s4) selector click English",
            rc == 0 and "LANGUAGE_SELECTED code=en" in out, out))
        rc, out, _ = run_app(
            st, "window 1280 800\nquit\n",
            extra=["--no-selector"], game_dir=jogo)
        results.append(check(
            "s5) --no-selector uses the last choice without hanging",
            rc == 0 and "LANGUAGE_SELECTOR" not in out
            and "LANGUAGE_SELECTED code=pt-br" in out, out))
        rc, out, _ = run_app(
            os.path.join(td, "s6"), "window 1280 800\nquit\n",
            extra=["--language", "en", "--selector"], game_dir=jogo)
        # s7) discreet credit in the selector footer: text pixels
        # in the credit band (y>=326) of case s's capture.
        sel_caps = [c for c in caps if c.endswith("_selector.png")]
        credit_px = 0
        if sel_caps:
            raw = png_rgb(sel_caps[0])
            stride = 1 + 640 * 3
            credit_px = sum(
                1 for y in range(326, 368) for x in range(120, 520)
                if raw[y * stride + 1 + x * 3:
                       y * stride + 4 + x * 3] == bytes((140, 148, 168)))
        results.append(check(
            "s7) selector with credit in the footer",
            credit_px > 200, "credit_px=%d" % credit_px))
        results.append(check(
            "s6) --language skips the selector",
            rc == 0 and "LANGUAGE_SELECTOR" not in out
            and "LANGUAGE_SELECTED code=en" in out, out))

    # t) whole PT-BR day 1: agenda DO IT, scene 701,
    # SD studying morning/afternoon (poll with no items does not hang)
    # to the end of the day; pe'/queroso normalization on display.
    # Points explicitly at lang/pt-br (previous translation), because
    # lang/pt-br-propria takes priority when present (section 55).
    if os.path.exists(os.path.join(LAB, "lang", "pt-br", "Datebr")):
        letters = [(734, 238), (382, 334), (798, 334), (318, 334),
                   (510, 334), (702, 334)]
        events = ("window 1280 800\nclick 640 700\nclick 640 700\n"
                  "click 640 344\n" + "".join(
                      "move %d %d\nclick %d %d\n" % (x, y, x, y)
                      for x, y in letters) +
                  "click 830 494\nclick 720 670\n" +
                  "click 640 700\n" * 15 +
                  "click 544 224\nmove 256 448\nclick 256 448\n" +
                  "click 640 700\n" * 25 + "click 120 700\n" +
                  "click 640 700\n" * 25 + "click 120 700\n" +
                  "click 640 700\n" * 350 + "wait 2500\nquit\n")
        with tempfile.TemporaryDirectory() as td:
            rc, out, caps = run_app(
                os.path.join(td, "t"), events,
                extra=["--language", "pt-br", "--translation-dir",
                       os.path.join(LAB, "lang", "pt-br")])
            night = capture_after_text(out, caps, "apagar_as_luzes")
            sleep = capture_after_text(out, caps, "indo_dormir")
            dawn = capture_after_text(out, caps, "dormi_bem")
            mn = mean_room(night) if night else (0, 0, 0)
            ms = mean_room(sleep) if sleep else (0, 0, 0)
            md = mean_room(dawn) if dawn else (0, 0, 0)
        results.append(check(
            "t) PT-BR day 1 without hanging in SD (morning/afternoon/end of day)",
            rc == 0 and "estudando_na_parte_da_tarde" in out
            and "Outro_dia_acabado" in out
            and "p\\xe9_para_o_col" in out
            and "[quero_s\\xf3_ter_sexo]" in out, out))
        # t2) room night tone (section 60): MG012 indices 12..14
        # blue when the light goes out, black when sleeping and warm
        # again at dawn. In 0.1.30 the three captures had the same
        # warm mean (119.9,102.4,74.6).
        ok_night = (mn[2] > mn[0] + 20 and 0 < max(ms) < 25 and
                    md[0] > md[2] + 30)
        results.append(check(
            "t2) room blue when the light goes out, black when sleeping, "
            "warm at dawn",
            ok_night,
            "night=%s sleep=%s dawn=%s" % (mn, ms, md)))

    # u) in-house translation priority (section 55): synthetic folder
    # with lang/pt-br and lang/pt-br-propria (one-byte fixtures);
    # --language pt-br picks the in-house one and --translation-dir
    # lang/pt-br goes back to the previous one.
    if all(os.path.exists(p) for p in GAME_FILES):
        with tempfile.TemporaryDirectory() as td:
            jogo = os.path.join(td, "jogo")
            for sub in ("pt-br", "pt-br-propria"):
                os.makedirs(os.path.join(jogo, "lang", sub))
            for nome in ("DATE", "DATG", "MRS", "MIDI", "EFF",
                         "SAVE", "END"):
                os.symlink(os.path.join(LAB, nome),
                           os.path.join(jogo, nome))
            with open(os.path.join(LAB, "DATE"), "rb") as f:
                base = bytearray(f.read())
            pos = base.find(b"rainy")
            assert pos > 0
            for sub, byte in (("pt-br", 0xE9), ("pt-br-propria", 0xE3)):
                data = bytearray(base)
                data[pos + 1] = byte
                with open(os.path.join(jogo, "lang", sub, "Datebr"),
                          "wb") as f:
                    f.write(data)
            rc, out, _ = run_app(
                os.path.join(td, "u"), "window 1280 800\nquit\n",
                extra=["--language", "pt-br"], game_dir=jogo)
            results.append(check(
                "u) pt-br uses lang/pt-br-propria when present",
                rc == 0 and "lang/pt-br-propria/Datebr" in out, out))
            rc, out, _ = run_app(
                os.path.join(td, "u2"), "window 1280 800\nquit\n",
                extra=["--language", "pt-br", "--translation-dir",
                       os.path.join(jogo, "lang", "pt-br")],
                game_dir=jogo)
            results.append(check(
                "u2) --translation-dir lang/pt-br goes back to the previous one",
                rc == 0 and "lang/pt-br/Datebr" in out
                and "pt-br-propria" not in out, out))

    # v) pt-br graphics by overlay (sections 56-58): same flow in
    # pt-br and en; sprite labels change only in the panel regions,
    # English without overlay.
    if os.path.exists(os.path.join(LAB, "lang", "pt-br-propria",
                                   "Datebr")):
        with tempfile.TemporaryDirectory() as td:
            ev_title = "window 1280 800\nclick 640 700\nclick 640 700\nquit\n"
            _, _, caps_pt = run_app(os.path.join(td, "vpt"), ev_title,
                                    extra=["--language", "pt-br"])
            _, _, caps_en = run_app(os.path.join(td, "ven"), ev_title,
                                    extra=["--language", "en"])
            ev_room = ("window 1280 800\nclick 640 700\nclick 640 376\n"
                       "click 640 376\nclick 400 280\nclick 544 224\n"
                       "click 640 700\nclick 544 224\nclick 640 700\n"
                       "click 544 224\nquit\n")
            _, _, room_pt = run_app(os.path.join(td, "vrpt"), ev_room,
                                    extra=["--language", "pt-br"])
            _, _, room_en = run_app(os.path.join(td, "vren"), ev_room,
                                    extra=["--language", "en"])
            # August (slot 0, AGO 30 SAB): month/weekday from the
            # MOJI atlas with srcY (section 58)
            ev_aug = ("window 1280 800\nclick 640 700\n"
                      "click 640 376\nclick 640 376\nclick 400 204\n"
                      "click 544 224\nclick 640 700\nclick 544 224\n"
                      "click 640 700\nclick 544 224\nwait 2000\nquit\n")
            _, _, aug_pt = run_app(os.path.join(td, "vapt"), ev_aug,
                                   extra=["--language", "pt-br"])
            _, _, aug_en = run_app(os.path.join(td, "vaen"), ev_aug,
                                   extra=["--language", "en"])
            ok = len(caps_pt) >= 1 and len(caps_en) >= 1 \
                and len(room_pt) >= 1 and len(room_en) >= 1 \
                and len(aug_pt) >= 1 and len(aug_en) >= 1
            if ok:
                t_pt, t_en = caps_pt[-1], caps_en[-1]
                r_pt, r_en = room_pt[-1], room_en[-1]
                # zero residue (section 57): no white pixel from the
                # English label in the bands between title panel lines
                # (step 16, ink y167+16i..178+16i) or to the left of
                # the status bar (x<518)
                gap_white = sum(
                    white_pixels_box(t_pt, 254, 180 + i * 16, 386,
                                     183 + i * 16)
                    for i in range(4))
                # zero leakage (sections 58-59): whole PT label inside
                # the box, with frame clearance like the English one
                # (ink from x536, separator redrawn at x584, number
                # intact on the right); nothing over the x512-526 frame
                # (ornament also in English), nothing in the x527-535
                # gap or between the label end and the number x579-605
                status_left = white_pixels_box(r_pt, 512, 0, 527, 288)
                status_gap = white_pixels_box(r_pt, 527, 0, 536, 288)
                status_sep = white_pixels_box(r_pt, 579, 0, 606, 288)
                status_inside = white_pixels_box(r_pt, 536, 0, 579, 288)
                status_left_en = white_pixels_box(r_en, 512, 0, 527, 288)
                ok = (
                    # title panel translated, rest unchanged
                    diff_pixels_box(t_pt, t_en, 248, 156, 400, 260) > 400
                    and diff_pixels_box(t_pt, t_en, 0, 0, 640, 140) < 50
                    and gap_white == 0
                    and status_left == status_left_en  # frame identical to en
                    and status_gap == 0  # frame clearance, as in en
                    and status_sep == 0
                    and status_inside > 80
                    # AGO/SAB translated (month and weekday differ from en)
                    and diff_pixels_box(aug_pt[-1], aug_en[-1],
                                        536, 320, 640, 352) > 50
                    # status and date translated in the room
                    and diff_pixels_box(r_pt, r_en, 512, 0, 640, 240) > 400
                    and diff_pixels_box(r_pt, r_en, 512, 320, 640, 400) > 100)
            results.append(check(
                "v) pt-br graphics by overlay, en intact", ok))

            # agenda calendar (section 65): flat CARENDA at dst 200,8
            # in all three months; pt translates the header, weekdays
            # and events, numbers and the rest intact.
            ev_cal = ("window 1280 800\nclick 640 700\n"
                      "click 640 376\nclick 640 376\n"
                      "click 400 204\nclick 544 224\nclick 640 700\n"
                      "click 544 224\nclick 640 700\nclick 544 224\n"
                      "wait 1000\nclick 248 380\nwait 1000\n"
                      "click 464 64\nwait 1000\nclick 712 64\n"
                      "wait 1000\nclick 712 64\nwait 1000\nquit\n")
            _, out_cal_pt, cal_pt = run_app(
                os.path.join(td, "vcpt"), ev_cal,
                extra=["--language", "pt-br"])
            _, out_cal_en, cal_en = run_app(
                os.path.join(td, "vcen"), ev_cal,
                extra=["--language", "en"])
            cal_ok = True
            for pc in ("0x620", "0x651", "0x691"):  # JUL/AGO/SET
                p_pt = captures_at_pc(out_cal_pt, cal_pt, pc)
                p_en = captures_at_pc(out_cal_en, cal_en, pc)
                if not p_pt or not p_en:
                    cal_ok = False
                    break
                a, b = p_pt[-1], p_en[-1]
                cal_ok = cal_ok and (
                    # header+weekday+events translated
                    diff_pixels_box(a, b, 208, 20, 384, 68) > 800
                    and diff_pixels_box(a, b, 244, 212, 384, 284) > 300
                    # zero residue: day and event numbers
                    # byte-identical to English
                    and diff_pixels_box(a, b, 208, 68, 384, 212) == 0
                    and diff_pixels_box(a, b, 208, 212, 244, 284) == 0)
            results.append(check(
                "v2) pt-br calendar JUL/AGO/SET, numbers intact",
                cal_ok))

            # back-streets shop blackjack (SHOP): legitimate route
            # title -> slot 0 -> agenda DAY TIME=SHOPPING -> DO IT
            # -> back streets -> play a game -> play the game ->
            # stand (20 vs 19, win). WIN POINT and the TRUMP2 atlas
            # WIN!/LOSE balloons translated only in pt-br; cards and
            # numbers byte-identical to English.
            dlg = "click 900 700\nwait 300\n"
            ev_bj = ("window 1280 800\nclick 640 700\nwait 300\n"
                     "click 640 376\nwait 300\nclick 640 376\nwait 300\n"
                     "click 400 204\nwait 300\nclick 544 224\nwait 500\n"
                     "click 640 700\nwait 300\nclick 544 224\nwait 300\n"
                     "click 640 700\nwait 300\nclick 544 224\nwait 500\n"
                     "move 256 192\nclick 256 192\nwait 300\n"
                     "move 510 504\nclick 510 504\nwait 500\n"
                     "move 256 448\nclick 256 448\nwait 1000\n"
                     "click 900 700\nwait 500\n"
                     "move 200 736\nclick 200 736\nwait 500\n"
                     + dlg * 8
                     + "move 200 700\nclick 200 700\nwait 500\n"
                     + dlg * 4
                     + "move 200 700\nclick 200 700\nwait 1000\n"
                     + dlg * 6
                     + "move 200 700\nclick 200 700\nwait 800\n"
                     + dlg * 3
                     + "wait 1000\nquit\n")
            _, out_bj_pt, bj_pt = run_app(
                os.path.join(td, "vbpt"), ev_bj,
                extra=["--language", "pt-br"])
            _, out_bj_en, bj_en = run_app(
                os.path.join(td, "vben"), ev_bj,
                extra=["--language", "en"])
            bj_ok = bool(bj_pt) and bool(bj_en) \
                and "member=SHOP" in out_bj_pt
            if bj_ok:
                a, b = bj_pt[-1], bj_en[-1]
                bj_ok = (
                    # PONTOS and PERDEU/VENCEU! balloons translated
                    diff_pixels_box(a, b, 28, 120, 120, 190) > 300
                    and diff_pixels_box(a, b, 8, 16, 128, 112) > 300
                    and diff_pixels_box(a, b, 8, 192, 128, 288) > 300
                    # box numbers intact (points and yen)
                    and diff_pixels_box(a, b, 88, 126, 112, 144) == 0
                    and diff_pixels_box(a, b, 70, 160, 112, 180) == 0
                    # cards, deck and table outside the labels unchanged
                    and diff_pixels_box(a, b, 128, 8, 512, 296) == 0)
            results.append(check(
                "v3) pt-br blackjack PONTOS/PERDEU/VENCEU!, "
                "cards and numbers intact", bj_ok))


    results.append(check(
        "original SAVE/END intact",
        sha(os.path.join(LAB, "SAVE")) == orig_save
        and sha(os.path.join(LAB, "END")) == orig_end))

    print("---")
    n_ok = sum(1 for r in results if r)
    print("%d/%d cases PASS" % (n_ok, len(results)))
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
