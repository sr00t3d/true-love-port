#!/usr/bin/env python3
"""Icone/background PS4/PS3 fieis a arte do jogo TrueLove.

Base: captura real da tela de titulo do jogo (title_splash.png, 640x400,
sem menu). A arte do jogo mesmo e usada no pacote privado; risco de direito
autoral declarado no README dos ports. Nada publico.

Limpeza minima sobre a captura: apaga o "CLICK MOUSE" e o selo X da
interface do port (fundo branco original), restaura a moldura rosa.
Credito discreto do port no rodape do background.
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

PINK = (255, 110, 190)
CREDIT = (170, 120, 160)
FONT = "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"


def clean_splash(src, menu_src=None):
    img = Image.open(src).convert("RGB")  # 640x400
    if menu_src and os.path.exists(menu_src):
        # Rodape da captura do titulo com menu (1280x800, 2x exato):
        # mesmo rodape original, sem CLICK MOUSE nem selo X do port,
        # com SOFTWARE HOUSE PARSLEY 1996,1999 inteiro.
        menu = Image.open(menu_src).convert("RGB").resize(
            (640, 400), Image.NEAREST)
        img.paste(menu.crop((0, 278, 640, 400)), (0, 278))
    else:
        d = ImageDraw.Draw(img)
        d.rectangle([215, 283, 425, 318], fill=(255, 255, 255))
        d.rectangle([604, 368, 635, 395], fill=(255, 255, 255))
    return img


def background(splash, path):
    """1920x1080: arte do titulo em destaque sobre o branco do jogo."""
    art = splash.resize((1728, 1080), Image.LANCZOS)
    img = Image.new("RGB", (1920, 1080), (255, 255, 255))
    img.paste(art, (96, 0))
    d = ImageDraw.Draw(img)
    fnt = ImageFont.truetype(FONT, 30)
    d.text((48, 1012), "Unofficial port by Percio Castelo",
           font=fnt, fill=CREDIT)
    img.save(path, "PNG", optimize=True)
    print(path, img.size, img.mode)


def icon_ps4(splash, path):
    """512x512: logo True Love (katakana + script + floreio) inteiro."""
    logo = splash.crop((0, 48, 640, 262))  # 640x214
    img = Image.new("RGB", (640, 640), (255, 255, 255))
    img.paste(logo, (0, 213))
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, 639, 639], outline=(255, 170, 220), width=6)
    img = img.resize((512, 512), Image.LANCZOS)
    img.save(path, "PNG", optimize=True)
    print(path, img.size, img.mode)


def icon_ps3(splash, path):
    """320x176: tela de titulo inteira enquadrada."""
    art = splash.resize((282, 176), Image.LANCZOS)
    img = Image.new("RGB", (320, 176), (255, 255, 255))
    img.paste(art, (19, 0))
    img.save(path, "PNG", optimize=True)
    print(path, img.size, img.mode)


def pic0_ps3(splash, path):
    """Overlay XMB 1000x560 com alfa: placa do logo no canto inferior."""
    img = Image.new("RGBA", (1000, 560), (0, 0, 0, 0))
    logo = splash.crop((0, 48, 640, 262)).resize((560, 187), Image.LANCZOS)
    plate = Image.new("RGBA", (584, 235), (255, 255, 255, 255))
    plate.paste(logo, (12, 8))
    d = ImageDraw.Draw(plate)
    d.rectangle([0, 0, 583, 234], outline=(255, 170, 220, 255), width=3)
    fnt = ImageFont.truetype(FONT, 22)
    d.text((16, 200), "Unofficial port by Percio Castelo",
           font=fnt, fill=CREDIT + (255,))
    img.paste(plate, (392, 301))
    img.save(path, "PNG", optimize=True)
    print(path, img.size, img.mode)


if __name__ == "__main__":
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "title_splash.png")
    out = os.path.dirname(os.path.abspath(__file__))
    menu_src = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "title_menu.png")
    splash = clean_splash(src, menu_src)
    splash.save(os.path.join(out, "title_clean.png"))
    icon_ps4(splash, os.path.join(out, "ps4_icon0.png"))
    background(splash, os.path.join(out, "ps4_pic0.png"))
    background(splash, os.path.join(out, "ps4_pic1.png"))
    icon_ps3(splash, os.path.join(out, "ps3_ICON0.PNG"))
    background(splash, os.path.join(out, "ps3_PIC1.PNG"))
    pic0_ps3(splash, os.path.join(out, "ps3_PIC0.PNG"))
