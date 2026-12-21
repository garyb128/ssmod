"""Builds src/icons.bin from the CC0 controller icon pack ("Default" style):
Free Input Prompts by Julio Cacko, https://juliocacko.itch.io/free-input-prompts

Usage: python tools/make_icons.py <pack folder holding XGamepad and SGamepad>

Output: 2 families (Xbox, Nintendo) x 16 icons, each 64x64 BGRA, in the order of
kPackOrder in src/input.cpp.
"""
import sys
from pathlib import Path
from PIL import Image

SIZE = 64
# east, south, north, west (the game's own icon order), L1, R1, L2, R2, L3, R3, start, back, d-pad up, down, left, right
FAMILIES = [
    ("XGamepad/Default/T_X_", ["B_Color", "A_Color", "Y_Color", "X_Color", "LB", "RB", "LT", "RT", "Left_Stick_Click",
                                "Right_Stick_Click", "X", "Share", "Dpad_Up", "Dpad_Down", "Dpad_Left", "Dpad_Right"]),
    ("SGamepad/Default/T_S_", ["A", "B", "X", "Y", "LB", "RB", "LT", "RT", "L", "R", "Plus", "Minus", "Dpad_Up",
                                "Dpad_Down", "Dpad_Left", "Dpad_Right"]),
]

pack = Path(sys.argv[1])
out = bytearray()
for prefix, names in FAMILIES:
    for name in names:
        # Scale with premultiplied alpha so transparent pixels do not bleed into the edges.
        im = Image.open(pack / f"{prefix}{name}.png").convert("RGBA")
        im = im.crop(im.getchannel("A").getbbox()).convert("RGBa")  # drop the pack's margins
        im.thumbnail((SIZE, SIZE), Image.LANCZOS)
        im = im.convert("RGBA")
        cell = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
        cell.paste(im, ((SIZE - im.width) // 2, (SIZE - im.height) // 2))
        r, g, b, a = cell.split()
        out += Image.merge("RGBA", (b, g, r, a)).tobytes()
dst = Path(__file__).resolve().parent.parent / "src" / "icons.bin"
dst.write_bytes(out)
print(dst, len(out))
