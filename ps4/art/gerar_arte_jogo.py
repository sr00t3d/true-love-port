#!/usr/bin/env python3
"""PS4/PS3 icon/background faithful to the TrueLove game art.

Base: a real capture of the game title screen (title_splash.png,
640x400, no menu). The game art itself is used in the private
package; copyright risk declared in the ports' README. Nothing public.

Minimal cleanup over the capture: erases the "CLICK MOUSE" text and
the X badge from the port interface (original white background),
restores the pink frame. Discreet port credit in the background footer.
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
        # Footer from the title-with-menu capture (1280x800, exact 2x):
        # the same original footer, without CLICK MOUSE or the port's
        # X badge, with SOFTWARE HOUSE PARSLEY 1996,1999 complete.
        menu = Image.open(menu_src).convert("RGB").resize(
            (640, 400), Image.NEAREST)
        img.paste(menu.crop((0, 278, 640, 400)), (0, 278))
    else:
        d = ImageDraw.Draw(img)
        d.rectangle([215, 283, 425, 318], fill=(255, 255, 255))
        d.rectangle([604, 368, 635, 395], fill=(255, 255, 255))
    return img


def background(splash, path):
    """1920x1080: title art featured over the game's white."""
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
    """512x512: the whole True Love logo (katakana + script + flourish)."""
    logo = splash.crop((0, 48, 640, 262))  # 640x214
    img = Image.new("RGB", (640, 640), (255, 255, 255))
    img.paste(logo, (0, 213))
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, 639, 639], outline=(255, 170, 220), width=6)
    img = img.resize((512, 512), Image.LANCZOS)
    img.save(path, "PNG", optimize=True)
    print(path, img.size, img.mode)


def icon_ps3(splash, path):
    """320x176: the whole title screen framed."""
    art = splash.resize((282, 176), Image.LANCZOS)
    img = Image.new("RGB", (320, 176), (255, 255, 255))
    img.paste(art, (19, 0))
    img.save(path, "PNG", optimize=True)
    print(path, img.size, img.mode)


def pic0_ps3(splash, path):
    """1000x560 XMB overlay with alpha: logo plate in the lower corner."""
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
