#!/usr/bin/env python3
"""Icone .ico multi-tamanho do TrueLove.exe a partir da arte do titulo.

Mesma fonte e mesma limpeza dos consoles (ps4/art/gerar_arte_jogo.py):
captura real da tela de titulo (title_splash.png + rodape de
title_menu.png), logo inteiro sobre o branco do jogo, moldura rosa.
A arte do jogo mesmo e usada no icone do pacote/repo privado;
risco de direito autoral declarado no README. Nada publico.

Uso: python3 gerar_icone.py [saida.ico]
Padrao: truelove.ico ao lado deste script. Requer Pillow.
"""
import os
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.join(HERE, "..", "ps4", "art")


def clean_splash():
    img = Image.open(os.path.join(ART, "title_splash.png")).convert("RGB")
    menu_path = os.path.join(ART, "title_menu.png")
    if os.path.exists(menu_path):
        menu = Image.open(menu_path).convert("RGB").resize(
            (640, 400), Image.NEAREST)
        img.paste(menu.crop((0, 278, 640, 400)), (0, 278))
    return img


def icon_image(splash):
    """512x512: logo True Love inteiro, como o icon0 do PS4."""
    logo = splash.crop((0, 48, 640, 262))  # 640x214
    img = Image.new("RGB", (640, 640), (255, 255, 255))
    img.paste(logo, (0, 213))
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, 639, 639], outline=(255, 170, 220), width=6)
    return img.resize((512, 512), Image.LANCZOS)


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        HERE, "truelove.ico")
    img = icon_image(clean_splash())
    sizes = [(16, 16), (24, 24), (32, 32), (48, 48), (64, 64),
             (128, 128), (256, 256)]
    img.save(out, format="ICO", sizes=sizes)
    print(out, os.path.getsize(out), "bytes, tamanhos",
          [s[0] for s in sizes])
