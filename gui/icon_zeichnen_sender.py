#!/usr/bin/env python3
"""icon_zeichnen_sender.py - zeichnet das Icon der Sender-GUI: Sendemast mit bunten Funkwellen auf dunklem Grund.

Erzeugt esp32_sender_256/128/64/48.png und esp32_sender.ico im Ordner des Skripts.
"""
from pathlib import Path
from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
S = 1024


def zeichnen():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([20, 20, S - 20, S - 20], radius=170, fill=(12, 16, 40, 255))
    # Sendemast (Gitter) in der Mitte unten
    cx = 512
    d.polygon([(cx - 150, 900), (cx - 20, 380), (cx + 20, 380), (cx + 150, 900)], outline=(210, 215, 230, 255), width=22)
    for y, b in ((820, 130), (700, 100), (580, 70), (470, 45)):
        d.line([(cx - b, y), (cx + b, y - 70)], fill=(210, 215, 230, 255), width=16)
        d.line([(cx + b, y), (cx - b, y - 70)], fill=(210, 215, 230, 255), width=16)
    d.ellipse([cx - 55, 310, cx + 55, 420], fill=(255, 70, 70, 255))          # Antennenspitze
    # Funkwellen links und rechts in Regenbogenfarben
    farben = [(255, 220, 0), (255, 140, 0), (255, 60, 60), (200, 70, 255)]
    for i, c in enumerate(farben):
        r = 130 + i * 95
        w = 34
        d.arc([cx - r, 365 - r, cx + r, 365 + r], 200, 250, fill=c + (255,), width=w)
        d.arc([cx - r, 365 - r, cx + r, 365 + r], 290, 340, fill=c + (255,), width=w)
    return img


def main():
    img = zeichnen()
    for n in (256, 128, 64, 48):
        img.resize((n, n), Image.LANCZOS).save(HERE / ("esp32_sender_%d.png" % n))
    img.resize((256, 256), Image.LANCZOS).save(HERE / "esp32_sender.ico", sizes=[(256, 256), (128, 128), (64, 64), (48, 48), (32, 32), (16, 16)])
    print("Icons geschrieben")


if __name__ == "__main__":
    main()
