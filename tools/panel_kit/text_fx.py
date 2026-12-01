"""Multi-pass text for the panel kit's text recipes (reference for the client's draw lists).

Every pass is the SAME glyph run drawn again, offset and recoloured, so the client reproduces it with one
draw_text call per pass (colour + alpha), no blur and no shader:

    render(canvas, xy, text, style, anchor)   draws the passes back to front: shadow, then fill
    glyph_mask(text, style)                    the glyph run as an L mask (used to measure ink widths)

style keys:
  face             serif | tahoma, or either with _bold (staged/client/data/general/fonts)
  px               font size in px
  fill             (r, g, b); alpha = fill alpha 0..1 (default 1)
  tracking         extra px between letters (default 0)
  semi_bold        True: the run and a half-opaque copy 1 px to its right, the letters 1 px further apart (the client's at 1:1)
  smooth           True: rasterised 8 times larger, unhinted, box-filtered down
  strong           True: the coverage raised to 1/2.2 (Photoshop's "Strong" antialiasing)
  additive         True: the passes add to the canvas
  shadow           {"dx", "dy", "color", "alpha"}
anchors: la (top-left of the ascent box), mm (ink centre), cap (x = ink centre, y = cap-height centre),
rcap / lcap (x = right / left ink edge, y = cap-height centre), ink (top-left of the ink box).
"""
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
FONTS = os.path.join(ROOT, "staged", "client", "data", "general", "fonts")
FACES = {"serif": "liberation_serif_regular.ttf", "tahoma": "wine_tahoma.ttf",
		 "serif_bold": "liberation_serif_bold.ttf", "tahoma_bold": "wine_tahoma_bold.ttf"}
PAD = 6


def font(face, px):
	return ImageFont.truetype(os.path.join(FONTS, FACES[face]), px)


def glyph_mask(text, style):
	"""Render the glyph run once as an L mask (PAD px margin). Returns mask, pad, ascent."""
	f = font(style.get("face", "serif"), style["px"])
	tracking = style.get("tracking", 0) + (1 if style.get("semi_bold") else 0)
	if tracking:
		w = int(sum(f.getlength(c) + tracking for c in text)) + 2 * PAD
	else:
		w = int(f.getlength(text)) + 2 * PAD
	asc, desc = f.getmetrics()
	if style.get("smooth"):
		n = 8
		big = font(style.get("face", "serif"), style["px"] * n)
		m = Image.new("L", ((w + 2) * n, (asc + desc + 2 * PAD) * n), 0)
		d, x = ImageDraw.Draw(m), PAD * n
		for c in text:
			d.text((x, (PAD + asc) * n), c, font=big, fill=255, anchor="ls")
			x += big.getlength(c) + tracking * n
		return m.resize((w + 2, asc + desc + 2 * PAD), Image.BOX), PAD, asc
	m = Image.new("L", (w, asc + desc + 2 * PAD), 0)
	d = ImageDraw.Draw(m)
	if tracking:
		x = PAD
		for c in text:
			d.text((x, PAD), c, font=f, fill=255)
			x += f.getlength(c) + tracking
	else:
		d.text((PAD, PAD), text, font=f, fill=255)
	if style.get("semi_bold"):
		a = np.asarray(m).astype(np.float32) / 255.0
		copy = np.roll(a, 1, 1) * 0.5
		m = Image.fromarray(np.rint((1 - (1 - a) * (1 - copy)) * 255).astype(np.uint8), "L")
	return m, PAD, asc


def passes(style):
	"""Ordered (dx, dy, rgb, alpha) draws, back to front."""
	out = []
	s = style.get("shadow")
	if s:
		out.append((s["dx"], s["dy"], tuple(s["color"]), s.get("alpha", 1.0)))
	out.append((0, 0, tuple(style.get("fill", (255, 255, 255))), style.get("alpha", 1.0)))
	return out


def render(canvas, xy, text, style, anchor="la"):
	"""Draw text with its passes onto canvas (RGBA). Returns the ink bbox of the fill pass on the canvas."""
	m, pad, _ = glyph_mask(text, style)
	mw, mh = m.size
	ink = m.getbbox()
	x, y = xy
	if anchor == "mm":
		x, y = x - (ink[0] + ink[2]) // 2, y - (ink[1] + ink[3]) // 2
	elif anchor in ("cap", "rcap", "lcap"):
		hb = font(style.get("face", "serif"), style["px"]).getbbox("H")
		if anchor == "cap":
			x = x - (ink[0] + ink[2]) // 2
		elif anchor == "rcap":
			x = x - ink[2]
		else:
			x = x - ink[0]
		y = y - (2 * pad + hb[1] + hb[3]) // 2
	elif anchor == "ink":
		x, y = x - ink[0], y - ink[1]
	else:
		x, y = x - pad, y - pad
	alpha_fill = np.asarray(m).astype(np.float32) / 255.0
	if style.get("strong"):
		alpha_fill = alpha_fill ** (1 / 2.2)
	for dx, dy, color, a in passes(style):
		rgb = np.broadcast_to(np.array(color, np.float32), (mh, mw, 3))
		layer = np.dstack([rgb, alpha_fill * a * 255]).astype(np.uint8)
		if style.get("additive"):
			box = (x + dx, y + dy, x + dx + mw, y + dy + mh)
			under = np.asarray(canvas.crop(box)).astype(np.float32)
			under[..., :3] += layer[..., :3] * (layer[..., 3:] / 255.0)
			canvas.paste(Image.fromarray(np.clip(under, 0, 255).astype(np.uint8), "RGBA"), box)
			continue
		canvas.alpha_composite(Image.fromarray(layer, "RGBA"), (x + dx, y + dy))
	return (x + ink[0], y + ink[1], x + ink[2], y + ink[3])
