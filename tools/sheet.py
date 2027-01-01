#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = ["pillow"]
# ///
"""Put screenshots side by side on one sheet: sheet.py OUT.png COLUMNS IMAGE..."""
import sys
from PIL import Image
out, cols, files = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
ims = [Image.open(f).convert("RGB") for f in files]
w, h = ims[0].size
sheet = Image.new("RGB", (cols * (w + 4), -(-len(ims) // cols) * (h + 4)), (90, 90, 90))
for i, im in enumerate(ims):
    sheet.paste(im, (i % cols * (w + 4) + 2, i // cols * (h + 4) + 2))
sheet.resize((sheet.width * 2, sheet.height * 2), Image.NEAREST).save(out)
