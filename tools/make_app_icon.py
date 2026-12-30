#!/usr/bin/env python3
# 
# Copyright 2026 Termux NPU contributors
# 
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
# 
# http://www.apache.org/licenses/LICENSE-2.0
# 
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
# 
"""Generate a Termux-style terminal icon with an NPU label."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
RES = ROOT / "server" / "app" / "src" / "main" / "res"
FONT = r"C:\Windows\Fonts\consolab.ttf"

BG = (10, 12, 13, 255)
BORDER = (39, 48, 44, 255)
PROMPT = (242, 246, 244, 255)
ACCENT = (61, 220, 132, 255)

BASES = {
    "mdpi": 48,
    "hdpi": 72,
    "xhdpi": 96,
    "xxhdpi": 144,
    "xxxhdpi": 192,
}
FOREGROUND_BASES = {
    "mdpi": 108,
    "hdpi": 162,
    "xhdpi": 216,
    "xxhdpi": 324,
    "xxxhdpi": 432,
}


def draw_mark(size: int, rounded: bool, circle: bool) -> Image.Image:
    img = Image.new("RGBA", (1024, 1024), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    if rounded or circle:
        if circle:
            d.ellipse((0, 0, 1023, 1023), fill=BG)
        else:
            d.rounded_rectangle((0, 0, 1023, 1023), radius=215, fill=BG)
        if not circle:
            d.rounded_rectangle((12, 12, 1011, 1011), radius=203, outline=BORDER, width=10)

    prompt_font = ImageFont.truetype(FONT, 340)
    npu_font = ImageFont.truetype(FONT, 220)
    d.text((512, 380), ">_", font=prompt_font, fill=PROMPT, anchor="mm")
    d.text((512, 690), "NPU", font=npu_font, fill=ACCENT, anchor="mm")
    return img


def draw_foreground() -> Image.Image:
    img = Image.new("RGBA", (1024, 1024), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    prompt_font = ImageFont.truetype(FONT, 340)
    npu_font = ImageFont.truetype(FONT, 220)
    # Scale the artwork into the safe zone of the 108dp adaptive canvas.
    mark = Image.new("RGBA", (1024, 1024), (0, 0, 0, 0))
    md = ImageDraw.Draw(mark)
    md.text((512, 380), ">_", font=prompt_font, fill=PROMPT, anchor="mm")
    md.text((512, 690), "NPU", font=npu_font, fill=ACCENT, anchor="mm")
    # The artwork is roughly 700x700.  Shrink it into the 66dp safe zone.
    safe = 690
    marker = mark.crop((162, 162, 862, 862)).resize((safe, safe), Image.Resampling.LANCZOS)
    img.alpha_composite(marker, ((1024 - safe) // 2, (1024 - safe) // 2))
    return img


def save_resized(img: Image.Image, directory: str, name: str, px: int):
    out = RES / directory
    out.mkdir(parents=True, exist_ok=True)
    img.resize((px, px), Image.Resampling.LANCZOS).save(out / name)


def main():
    full = draw_mark(1024, rounded=True, circle=False)
    round_icon = draw_mark(1024, rounded=False, circle=True)
    foreground = draw_foreground()
    for dpi, px in BASES.items():
        save_resized(full, f"mipmap-{dpi}", "ic_launcher.png", px)
        save_resized(round_icon, f"mipmap-{dpi}", "ic_launcher_round.png", px)
    for dpi, px in FOREGROUND_BASES.items():
        save_resized(foreground, f"mipmap-{dpi}", "ic_launcher_foreground.png", px)
    # Save a preview for review.
    full.resize((512, 512), Image.Resampling.LANCZOS).save(ROOT / "icon-preview.png")


if __name__ == "__main__":
    main()
