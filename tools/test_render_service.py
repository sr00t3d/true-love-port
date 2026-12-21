#!/usr/bin/env python3
"""Verifica a renderização 2D (Fase H).

Casos:
  a) agenda slot 0 com render: sprites/cópias/texto, captura PNG
     640x400 não-preta, opções ART/PLEASURE/FASHION desenhadas
  b) determinismo: mesmo fluxo duas vezes = mesmo hash de framebuffer
     e PNG byte-idêntico
  c) cadeia slot 2 com render: personagem com transparência b2=14,
     FX pass, textos de diálogo, TITLE final, sem falhas de sprite
  d) asset ausente: MRS inexistente falha tipado no log, sem crash
  e) adaptador SDL (se existir): dummy + --mrs-archive apresenta o
     framebuffer e grava captura com o mesmo hash do inspetor

Uso: python3 tools/test_render_service.py
"""
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
LAB = os.path.join(ROOT, "..")

GAME_FILES = [os.path.join(LAB, n) for n in ("DATE", "DATG", "MRS", "MIDI", "EFF", "SAVE", "END")]
def skip_without_game():
    """Pacote de distribuição não traz arquivos do jogo: casos que os
    exigem pulam com aviso explícito (nunca contam como passados)."""
    if all(os.path.exists(p) for p in GAME_FILES):
        return False
    print("SKIP casos com arquivos do jogo (ausentes; forneça-os na "
          "pasta pai ou rode no lab)")
    return True
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
SDL_BIN = os.path.join(ROOT, "build", "truelove_ui")
DATE = os.path.join(LAB, "DATE")
MRS = os.path.join(LAB, "MRS")

AGENDA_INPUTS = "click 272,112 menu_item0\nhover 128,96 agenda\nclick 128,96 confirma\n"


def run_flow(slot, inputs, mrs=MRS, capture=True):
    td = tempfile.mkdtemp()
    save = os.path.join(td, "SAVE_run")
    end = os.path.join(td, "END_run")
    shutil.copyfile(os.path.join(LAB, "SAVE"), save)
    shutil.copyfile(os.path.join(LAB, "END"), end)
    inp = os.path.join(td, "inputs.txt")
    with open(inp, "w") as f:
        f.write(inputs)
    cmd = [BIN, DATE, "--member", "MENU.DAT", "--flow", "0", "--ui-trace",
           "--input-file", inp, "--save-file", save, "--save-end", end,
           "--load-slot", str(slot), "--max-steps", "40000",
           "--mrs-archive", mrs]
    prefix = os.path.join(td, "cap")
    if capture:
        cmd += ["--render-capture", prefix]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=180)
    caps = {}
    for name in sorted(os.listdir(td)):
        if name.endswith(".png"):
            with open(os.path.join(td, name), "rb") as f:
                caps[name] = f.read()
    return p.returncode, p.stdout + p.stderr, caps, td


def run_name_flow(inputs):
    """Boot MAIN -> TITLE -> START -> tela de nome, cliques em
    coordenadas de jogo; captura final é a tela de nome."""
    td = tempfile.mkdtemp()
    save = os.path.join(td, "SAVE_run")
    end = os.path.join(td, "END_run")
    shutil.copyfile(os.path.join(LAB, "SAVE"), save)
    shutil.copyfile(os.path.join(LAB, "END"), end)
    inp = os.path.join(td, "inputs.txt")
    with open(inp, "w") as f:
        f.write("click 320,350 titulo\nclick 320,350 menu\n"
                "click 320,172 start\n" + inputs)
    cmd = [BIN, DATE, "--member", "MAIN.DAT", "--flow", "0", "--entry",
           "--ui-trace", "--input-file", inp, "--save-file", save,
           "--save-end", end, "--max-steps", "60000",
           "--mrs-archive", MRS,
           "--render-capture", os.path.join(td, "cap")]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=180)
    caps = {}
    for name in sorted(os.listdir(td)):
        if name.endswith(".png"):
            with open(os.path.join(td, name), "rb") as f:
                caps[name] = f.read()
    return p.returncode, p.stdout + p.stderr, caps


def png_pixels(data):
    """Decodifica o PNG RGB do port (filtro none, zlib) -> (w,h,bytes)."""
    import zlib
    w, h = struct.unpack(">II", data[16:24])
    idat = b""
    pos = 8
    while pos < len(data):
        ln, = struct.unpack(">I", data[pos:pos + 4])
        tag = data[pos + 4:pos + 8]
        if tag == b"IDAT":
            idat += data[pos + 8:pos + 8 + ln]
        pos += 12 + ln
    raw = zlib.decompress(idat)
    stride = 1 + w * 3
    px = b"".join(raw[y * stride + 1:(y + 1) * stride] for y in range(h))
    return w, h, px


def count_color(data, rgb, box):
    w, h, px = png_pixels(data)
    x0, y0, x1, y1 = box
    n = 0
    for y in range(y0, y1):
        row = px[y * w * 3:(y + 1) * w * 3]
        for x in range(x0, x1):
            if tuple(row[x * 3:x * 3 + 3]) == rgb:
                n += 1
    return n


def png_size(data):
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    w, h = struct.unpack(">II", data[16:24])
    return w, h


def ink_bbox(data, box, rgb=(255, 255, 255)):
    """BBox da tinta rgb na caixa -> (largura, altura, pixels, gaps)."""
    w, h, px = png_pixels(data)
    x0, y0, x1, y1 = box
    pts = [(x, y) for y in range(y0, y1) for x in range(x0, x1)
           if tuple(px[(y * w + x) * 3:(y * w + x) * 3 + 3]) == rgb]
    if not pts:
        return 0, 0, 0, 0
    xs = [q[0] for q in pts]; ys = [q[1] for q in pts]
    cols = sorted(set(xs))
    gaps = sum(1 for a, b in zip(cols, cols[1:]) if b - a > 1)
    return max(xs) - min(xs) + 1, max(ys) - min(ys) + 1, len(pts), gaps


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-30:]))
    return cond


def main():
    results = []
    if skip_without_game():
        return 77

    # a) agenda
    rc, out, caps, td = run_flow(0, AGENDA_INPUTS)
    final = [v for k, v in caps.items() if "final" in k]
    results.append(check(
        "a) agenda renderiza cena+opções+texto",
        rc == 3 and "RENDER sprite name=MG012" in out
        and "RENDER sprite name=WINDOW" in out
        and "text=ART_LEARNING" in out and "text=PLEASURE" in out
        and "text=FASHION" in out
        and "text=please_establish_todays_schedule" in out
        and "sprite_failures=0" in out
        and final and png_size(final[0]) == (640, 400)
        and len(set(final[0])) > 20, out))
    agenda_hash = None
    for line in out.splitlines():
        if line.startswith("RENDER_SUMMARY"):
            agenda_hash = line.rsplit("hash=", 1)[-1]

    # b) determinismo
    rc2, out2, caps2, td2 = run_flow(0, AGENDA_INPUTS)
    same_png = caps.keys() == caps2.keys() and all(
        hashlib.sha256(caps[k]).hexdigest()
        == hashlib.sha256(caps2[k]).hexdigest() for k in caps)
    results.append(check(
        "b) determinismo de frame (hash+PNG idênticos)",
        rc2 == 3 and same_png and agenda_hash
        and f"hash={agenda_hash}" in out2, out2))

    # c) slot 2
    with open(os.path.join(ROOT, "tests", "slot2_inputs.txt")) as f:
        slot2_inputs = f.read()
    rc, out, caps, td = run_flow(2, slot2_inputs)
    results.append(check(
        "c) slot2 renderiza personagem/diálogo/TITLE sem falha",
        rc == 3 and "RENDER sprite name=DG010M" in out
        and "b2=14" in out and "RENDER fx_load name=DG010AA" in out
        and "fx_passes=6" in out and "sprite_failures=0" in out
        and "member=TITLE" in out and len(caps) >= 10, out))

    # d) asset ausente
    rc, out, caps, td = run_flow(0, AGENDA_INPUTS,
                                 mrs=os.path.join(td, "MRS_inexistente"))
    results.append(check(
        "d) MRS ausente falha tipado sem crash",
        rc == 3 and "sprite_fail" in out and "RENDER_SUMMARY" in out, out))

    # e) SDL dummy
    if os.path.exists(SDL_BIN):
        with tempfile.TemporaryDirectory() as td:
            save = os.path.join(td, "SAVE_run")
            end = os.path.join(td, "END_run")
            shutil.copyfile(os.path.join(LAB, "SAVE"), save)
            shutil.copyfile(os.path.join(LAB, "END"), end)
            ev = os.path.join(td, "events.txt")
            with open(ev, "w") as f:
                # janela 1280x800 escala 2: menu_item0 (272,112)->(544,224)
                f.write("window 1280 800\nclick 544 224\nmove 256 192\n"
                        "click 256 192\nquit\n")
            env = dict(os.environ, SDL_VIDEODRIVER="dummy",
                       SDL_AUDIODRIVER="dummy")
            p = subprocess.run(
                [SDL_BIN, DATE, "--member", "MENU.DAT", "--load-slot", "0",
                 "--save-file", save, "--save-end", end,
                 "--mrs-archive", MRS,
                 "--render-capture", os.path.join(td, "sdlcap"),
                 "--events", ev, "--max-frames", "200"],
                capture_output=True, text=True, timeout=180, env=env)
            out = p.stdout + p.stderr
            results.append(check(
                "e) adaptador SDL dummy apresenta framebuffer+captura",
                p.returncode == 0 and "RENDER_SUMMARY" in out
                and "RENDER_CAPTURE" in out and "ok=1" in out, out))
    else:
        print("SKIP e) truelove_ui ausente (sem SDL2)")

    # f) regressão (tela de nome): apagar com
    # GO BACK é rect cor=5; sem paleta global a rampa falsa pintava
    # verde-amarelado (185,199,9) sobre o campo. Com a paleta do
    # NAME3, cor=5 é o fundo pêssego (255,204,187) e o frame volta
    # byte-idêntico ao da tela de nome vazia.
    field = (224, 80, 320, 112)
    rc, out, caps = run_name_flow(
        "click 367,119 P\nclick 191,119 E\nclick 399,119 R\n"
        "click 351,247 goback\nclick 351,247 goback\n"
        "click 351,247 goback\n")
    final = [v for k, v in caps.items() if "final" in k]
    empty = [v for k, v in caps.items() if k.startswith("cap_005")]
    results.append(check(
        "f) apagar nome limpa sem fundo verde (paleta global)",
        rc == 3 and final and empty
        and count_color(final[0], (185, 199, 9), field) == 0
        and count_color(final[0], (255, 204, 187), field) > 3000
        and hashlib.sha256(final[0]).hexdigest()
        == hashlib.sha256(empty[0]).hexdigest(), out))

    # g) 'i' minúsculo desenha pixels (amostragem antiga pulava o
    # traço único: hash do frame não mudava ao escolher 'i').
    rc, out, caps = run_name_flow("click 255,167 i\n")
    final = [v for k, v in caps.items() if "final" in k]
    results.append(check(
        "g) 'i' minúsculo aparece no campo do nome",
        rc == 3 and "text=i" in out and final
        and count_color(final[0], (255, 255, 255), field) >= 5, out))


    # h) regressão (fonte do diálogo): escala
    # horizontal 13/20 sobre Liberation Sans espremia os glifos e
    # fundia letras ("Intellectual" com 41 px de tinta, ilegível).
    # Fonte condensada de métricas naturais, sem sobreposição,
    # dentro da caixa. Variante D SemiBold 19 em teste:
    # diálogo reflui (25 palavras/página),
    # textos fixos cabem (prompt e "Intellectual" maiores que
    # na B, sem estourar a região das opções).
    rc, out, caps = run_name_flow(
        "click 367,119 P\nclick 415,247 finish\n")
    final = [v for k, v in caps.items() if "final" in k]
    prompt = ink_bbox(final[0], (16, 328, 330, 344)) if final else (0,)*4
    intel = ink_bbox(final[0], (336, 344, 512, 358)) if final else (0,)*4
    results.append(check(
        "h) fonte do diálogo legível (largura natural, sem fundir)",
        rc == 3 and "Choose_the_main_character" in out and final
        and prompt[0] >= 230 and intel[0] >= 70 and intel[2] >= 250 and intel[3] >= 8
        and intel[0] < 512 - 336, out))

    # i) regressão (nome no diálogo): o corpo é
    # FF "my name is " 00, 0x0c VAR[141..148], FF ". I am..." 00.
    # O 0x00 encerra só o segmento de texto e volta à mini-ISA;
    # parar nele apagava o nome e o resto da frase. Nome misto,
    # maiúsculo, curto e vazio (padrão do script) na abertura.
    def name_opening(letters):
        clicks = "".join("click %d,%d letra\n" % xy for xy in letters)
        return run_name_flow(clicks + "click 415,247 finish\n"
                             "click 360,335 normal\n")
    mixed = [(367, 119), (191, 167), (399, 167), (159, 167),
             (255, 167), (351, 167)]  # Percio
    upper = [(x, 119) for x, _ in mixed]  # PERCIO
    rc, out, caps = name_opening(mixed)
    ink = max((ink_bbox(c, (16, 350, 512, 380)) for c in caps.values()),
              key=lambda b: b[2], default=(0, 0, 0, 0))
    results.append(check(
        "i) abertura interpola o nome digitado (Percio)",
        rc == 3 and "text=my_name_is_Percio._I_am_an_ordinary" in out
        and ink[0] >= 400 and ink[2] >= 500, out))
    rc, out, caps = name_opening(upper)
    results.append(check(
        "i2) abertura interpola o nome maiúsculo (PERCIO)",
        rc == 3 and "text=my_name_is_PERCIO._I_am_an_ordinary" in out, out))
    rc, out, caps = name_opening([(367, 119)])
    results.append(check(
        "i3) nome curto não quebra a interpolação",
        rc == 3 and "text=my_name_is_P._I_am_an_ordinary" in out, out))
    rc, out, caps = name_opening([])
    results.append(check(
        "i4) nome vazio usa o padrão do script",
        rc == 3 and "text=my_name_is_Daisuke._I_am_an_ordinary" in out, out))

    # j) regressao (vao do O): celula fixa de 8 px
    # por letra com fonte D; I (avanco 5, tinta 2 px) encostado
    # a esquerda abria vao de 6 px antes do O. Tinta centrada
    # na celula: maior vao interno de PERCIO <= 3 px.
    rc, out, caps = run_name_flow(
        "click 367,119 P\nclick 191,119 E\nclick 399,119 R\n"
        "click 159,119 C\nclick 255,119 I\nclick 351,119 O\n")
    final = [v for k, v in caps.items() if "final" in k]
    cols = []
    if final:
        w, h, px = png_pixels(final[0])
        cols = sorted({x for y in range(80, 112) for x in range(224, 320)
                       if tuple(px[(y * w + x) * 3:(y * w + x) * 3 + 3])
                       == (255, 255, 255)})
    gaps = [b - a - 1 for a, b in zip(cols, cols[1:])]
    results.append(check(
        "j) PERCIO sem vao antes do O (tinta centrada na celula)",
        rc == 3 and cols and max(gaps) <= 3
        and "xy=272,86 speaker=-1 protagonista=0 text=O" in out, out))

    # k) agenda vazada e fiel: o script emite fundo MG, textos
    # CHOICE_WINDOW e marcadores pretos 16x16 (rect cor=0 em
    # x=176); nenhum painel/retangulo atras das opcoes. O
    # 0x71 so registra texto (FUN_0040cf70), sem fundo proprio.
    rc, out, caps, _td = run_flow(
        0, "click 272,112 menu0\nhover 128,96 agenda\n")
    rects = [ln for ln in out.splitlines() if "RENDER rect" in ln]
    results.append(check(
        "k) agenda sem painel (fiel) com marcadores do script",
        rc == 3 and "text=ART_LEARNING" in out
        and "rect=176,88,16,16" in out
        and "rect=176,112,16,16" in out
        and "rect=176,136,16,16" in out
        and not any("rect=64," in ln or "rect=66," in ln
                    for ln in rects), out))

    # l) placas de fundo em perspectiva: faixa
    # diagonal CG050 (membro 824) e placas do hotel MG100
    # (membro 801803) ganham texto PT deformado por homografia
    # so em pt-br (--pt-br no inspetor); ingles byte-identico
    # ao fluxo sem a opcao e diferenca confinada as placas.
    def member_flow(member, portuguese):
        td = tempfile.mkdtemp()
        cmd = [BIN, DATE, "--member", member + ".DAT", "--flow", "0",
               "--skip-ui", "--max-steps", "20000",
               "--mrs-archive", MRS,
               "--render-capture", os.path.join(td, "cap")]
        if portuguese:
            cmd.insert(6, "--pt-br")
        p = subprocess.run(cmd, capture_output=True, text=True,
                           timeout=180)
        out = p.stdout + p.stderr
        caps = {}
        for name in sorted(os.listdir(td)):
            if name.endswith(".png"):
                with open(os.path.join(td, name), "rb") as f:
                    caps[name] = f.read()
        return out, caps

    def first_cap_after(out, caps, sprite):
        last = None
        for line in out.splitlines():
            if "sprite name=" in line:
                last = line.split("sprite name=")[1].split()[0]
            if "RENDER_CAPTURE" in line and last == sprite:
                name = os.path.basename(
                    line.split("path=")[1].split()[0])
                return caps.get(name)
        return None

    def diff_box(a, b, boxes):
        """(diff dentro das caixas, diff fora) entre dois PNG."""
        w, h, pa = png_pixels(a)
        _, _, pb = png_pixels(b)
        inside = outside = 0
        for y in range(h):
            for x in range(w):
                i = (y * w + x) * 3
                if pa[i:i + 3] == pb[i:i + 3]:
                    continue
                if any(x0 <= x < x1 and y0 <= y < y1
                       for x0, y0, x1, y1 in boxes):
                    inside += 1
                else:
                    outside += 1
        return inside, outside

    out_en, caps_en = member_flow("824", False)
    out_pt, caps_pt = member_flow("824", True)
    cap_en = first_cap_after(out_en, caps_en, "CG050")
    cap_pt = first_cap_after(out_pt, caps_pt, "CG050")
    inside, outside = (diff_box(cap_en, cap_pt, [(0, 40, 110, 185)])
                       if cap_en and cap_pt else (0, -1))
    results.append(check(
        "l) faixa CG050 PROMOCAO em perspectiva so pt-br",
        cap_en is not None and cap_pt is not None
        and inside > 300 and outside == 0,
        out_pt))
    out_en, caps_en = member_flow("801803", False)
    out_pt, caps_pt = member_flow("801803", True)
    # Primeira captura apos MG100 e fade preto; a placa so
    # aparece nas seguintes: usa a captura de maior diff.
    best = (0, -1)
    names = sorted(set(caps_en) & set(caps_pt))
    for name in names:
        if caps_en[name] == caps_pt[name]:
            continue
        d = diff_box(caps_en[name], caps_pt[name],
                     [(50, 120, 100, 180), (325, 115, 405, 170),
                      (435, 70, 505, 115)])
        if d[0] > best[0]:
            best = d
    results.append(check(
        "l2) placas MG100 em perspectiva so pt-br, diff confinado",
        best[0] > 300 and best[1] == 0, out_pt))

    print(f"{sum(results)}/{len(results)} render")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
