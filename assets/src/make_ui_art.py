"""Generate the in-game / installer UI art for SH4 (original artwork, no Konami assets).

Run:  .venv/Scripts/python assets/src/make_ui_art.py
Same pixel sizes as the SH3 slots they replace. Renders with headless Edge.
"""
import pathlib
import subprocess

from make_art import EDGE, GRIME, chain, ASSETS, OUT
from sh4_logo import FONT_CSS, logo_svg as sh4_logo_svg

INSTALLER = ASSETS.parent / "installer" / "assets"

FONT_SERIF = 'Cambria,"Times New Roman",serif'
FONT_SANS = '"Segoe UI",Arial,sans-serif'
ACC = "#e0673d"


def doc(w, h, body, bg="#0b0908", transparent=False):
    bgc = "transparent" if transparent else bg
    return f"""<!doctype html><html><head><meta charset="utf-8"><style>{FONT_CSS}
*{{margin:0;padding:0;box-sizing:border-box}}
html,body{{width:{w}px;height:{h}px;background:{bgc};overflow:hidden}}
svg{{position:absolute;inset:0}}
</style></head><body>{body}</body></html>"""


def grime(w, h, seed, freq=".008", fade="cfade", tiles=False):
    t = f'<rect width="{w}" height="{h}" fill="url(#tiles)"/>' if tiles else ""
    return GRIME.format(w=w, h=h, fadeid=fade, freq=freq, seed=seed, alpha=1.3, tiles=t)


def logo_svg(cx, cy, scale=1.0, sub=True):
    s = scale
    return f"""
 <g font-family='{FONT_SERIF}' text-anchor="middle">
  <text x="{cx}" y="{cy}" font-size="{96*s}" letter-spacing="{14*s}" fill="#f1ebe4">SILENT HILL 4</text>
 </g>
 <g font-family='{FONT_SANS}' text-anchor="middle">
  <line x1="{cx-270*s}" y1="{cy+48*s}" x2="{cx-150*s}" y2="{cy+48*s}" stroke="{ACC}" stroke-width="{2*s}"/>
  <line x1="{cx+150*s}" y1="{cy+48*s}" x2="{cx+270*s}" y2="{cy+48*s}" stroke="{ACC}" stroke-width="{2*s}"/>
  <text x="{cx}" y="{cy+59*s}" font-size="{30*s}" letter-spacing="{12*s}" fill="#d8cfc6">THE ROOM</text>
  {f'<text x="{cx}" y="{cy+104*s}" font-size="{22*s}" letter-spacing="{16*s}" font-weight="600" fill="{ACC}">REMASTER</text>' if sub else ''}
 </g>"""


# --- 302 apartment door, seen from inside, wide (title screen) -----------------
def door_scene(w, h, cx, scale):
    s = scale
    x0, y0 = cx - 145 * s, h * 0.10
    dw, dh = 290 * s, h * 0.86
    links = []
    for (ax, ay, bx, by) in [(x0 - 20 * s, y0 + dh * .30, x0 + dw + 20 * s, y0 + dh * .70),
                             (x0 - 20 * s, y0 + dh * .70, x0 + dw + 20 * s, y0 + dh * .30),
                             (x0 - 15 * s, y0 + dh * .50, x0 + dw + 15 * s, y0 + dh * .505)]:
        links.append(chain(ax, ay, bx, by, 13, w=40 * s, h=22 * s))
    return f"""
<svg width="{w}" height="{h}" viewBox="0 0 {w} {h}" xmlns="http://www.w3.org/2000/svg">
 <defs>
  <filter id="rust2"><feTurbulence type="fractalNoise" baseFrequency="{.03/s}" numOctaves="4" seed="11"/>
   <feColorMatrix values="0 0 0 0 .45 0 0 0 0 .12 0 0 0 0 .05 0 0 0 1.6 -.75"/></filter>
  <linearGradient id="dg" x1="0" x2="1"><stop offset="0" stop-color="#3b3430"/><stop offset=".5" stop-color="#4a423c"/><stop offset="1" stop-color="#2c2623"/></linearGradient>
  <radialGradient id="lamp" cx=".5" cy=".0" r=".9"><stop offset="0" stop-color="#e8b070" stop-opacity=".22"/><stop offset="1" stop-color="#000" stop-opacity="0"/></radialGradient>
  <clipPath id="dclip"><rect x="{x0}" y="{y0}" width="{dw}" height="{dh}"/></clipPath>
 </defs>
 <rect x="{cx-500*s}" y="0" width="{1000*s}" height="{h}" fill="url(#lamp)"/>
 <rect x="{x0-16*s}" y="{y0-14*s}" width="{dw+32*s}" height="{dh+14*s}" fill="#15100e" stroke="#2a221e" stroke-width="{4*s}"/>
 <rect x="{x0}" y="{y0}" width="{dw}" height="{dh}" fill="url(#dg)"/>
 <g clip-path="url(#dclip)"><rect x="{x0}" y="{y0}" width="{dw}" height="{dh}" filter="url(#rust2)"/></g>
 <rect x="{x0+28*s}" y="{y0+34*s}" width="{dw-56*s}" height="{dh*.38}" fill="none" stroke="#211b18" stroke-width="{5*s}" opacity=".7"/>
 <rect x="{x0+28*s}" y="{y0+dh*.48}" width="{dw-56*s}" height="{dh*.45}" fill="none" stroke="#211b18" stroke-width="{5*s}" opacity=".7"/>
 <circle cx="{cx}" cy="{y0+dh*.22}" r="{6*s}" fill="#0d0a09" stroke="#7d7365" stroke-width="{2*s}"/>
 <circle cx="{x0+dw-32*s}" cy="{y0+dh*.52}" r="{11*s}" fill="#8c8170"/>
 {''.join(links)}
 <rect x="{cx-29*s}" y="{y0+dh*.47}" width="{58*s}" height="{66*s}" rx="{6*s}" fill="#4b443d" stroke="#2c2622" stroke-width="{3*s}"/>
 <path d="M{cx-18*s} {y0+dh*.47} v{-22*s} a{18*s} {18*s} 0 0 1 {36*s} 0 v{22*s}" fill="none" stroke="#6f665e" stroke-width="{8*s}"/>
 <text x="{x0+90*s}" y="{y0+dh*.86}" font-family='{FONT_SERIF}' font-size="{30*s}" fill="#8a1d14" opacity=".85" transform="rotate(-6 {x0+90*s} {y0+dh*.86})">DON'T GO OUT</text>
</svg>"""


# --- the hole in the bathroom wall (warning / hole art) ------------------------
def hole_scene(w, h, cx, cy, r, seed=4):
    return f"""
<svg width="{w}" height="{h}" viewBox="0 0 {w} {h}" xmlns="http://www.w3.org/2000/svg">
 <defs>
  <radialGradient id="hg" cx=".5" cy=".5" r=".5"><stop offset="0" stop-color="#ff7a3c"/><stop offset=".25" stop-color="#c0301a"/>
   <stop offset=".6" stop-color="#3a0905"/><stop offset="1" stop-color="#050202"/></radialGradient>
  <radialGradient id="hh" cx=".5" cy=".5" r=".5"><stop offset="0" stop-color="#d23a1e" stop-opacity=".4"/><stop offset="1" stop-color="#d23a1e" stop-opacity="0"/></radialGradient>
  <filter id="rgh"><feTurbulence type="fractalNoise" baseFrequency="{20/r/ 6:.4f}" numOctaves="3" seed="{seed}"/><feDisplacementMap in="SourceGraphic" scale="{r*.25:.0f}"/></filter>
  <filter id="tex"><feTurbulence type="fractalNoise" baseFrequency=".6" numOctaves="2" seed="2"/>
   <feColorMatrix values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 .35 0"/></filter>
 </defs>
 <circle cx="{cx}" cy="{cy}" r="{r*1.8}" fill="url(#hh)"/>
 <g filter="url(#rgh)">
  <circle cx="{cx}" cy="{cy}" r="{r}" fill="#120806" stroke="#2b1a14" stroke-width="{r*.1}"/>
  <circle cx="{cx}" cy="{cy}" r="{r*.85}" fill="url(#hg)"/>
 </g>
 <circle cx="{cx}" cy="{cy}" r="{r*.85}" filter="url(#tex)"/>
 <g stroke="#1a0f0b" stroke-width="{r*.022:.1f}" fill="none" opacity=".9">
  <path d="M{cx-r*.95} {cy-r*.45} l{-r*.4} {-r*.2} l{-r*.35} {r*.12}"/>
  <path d="M{cx-r*.9} {cy+r*.55} l{-r*.4} {r*.3} l{-r*.25} {r*.45}"/>
  <path d="M{cx+r*.95} {cy-r*.6} l{r*.35} {-r*.35} l{r*.3} {-r*.05}"/>
  <path d="M{cx+r*.9} {cy+r*.6} l{r*.35} {r*.35} l{r*.12} {r*.6}"/>
 </g>
</svg>"""


# --- ritual circle (save overlay; original design, not an in-game symbol) -----
def ritual_circle(cx, cy, r, color="#b3261a", op=.85):
    import math
    glyphs = "ⵓⵔⵖⵙⵜⵞⵟⵠⵢⵣⵤⵥ"
    out = [f'<g fill="none" stroke="{color}" opacity="{op}">',
           f'<circle cx="{cx}" cy="{cy}" r="{r}" stroke-width="{r*.02}"/>',
           f'<circle cx="{cx}" cy="{cy}" r="{r*.86}" stroke-width="{r*.008}"/>',
           f'<circle cx="{cx}" cy="{cy}" r="{r*.45}" stroke-width="{r*.012}"/>',
           f'<circle cx="{cx}" cy="{cy}" r="{r*.2}" stroke-width="{r*.01}"/>']
    for k in range(21):
        a = 2 * math.pi * k / 21 - math.pi / 2
        x1, y1 = cx + r * .45 * math.cos(a), cy + r * .45 * math.sin(a)
        x2, y2 = cx + r * .86 * math.cos(a), cy + r * .86 * math.sin(a)
        out.append(f'<line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" stroke-width="{r*.006}"/>')
    pts = []
    for k in range(7):
        a = 2 * math.pi * (k * 3 % 7) / 7 - math.pi / 2
        pts.append(f"{cx + r*.45*math.cos(a):.1f},{cy + r*.45*math.sin(a):.1f}")
    out.append(f'<polygon points="{" ".join(pts)}" stroke-width="{r*.01}"/>')
    out.append("</g>")
    out.append(f'<g fill="{color}" opacity="{op}" font-family="Segoe UI Symbol,Ebrima,serif" font-size="{r*.09:.0f}" text-anchor="middle">')
    for k in range(21):
        a = 2 * math.pi * (k + .5) / 21 - math.pi / 2
        x, y = cx + r * .93 * math.cos(a), cy + r * .93 * math.sin(a) + r * .03
        rot = math.degrees(a) + 90
        out.append(f'<text x="{x:.1f}" y="{y:.1f}" transform="rotate({rot:.1f} {x:.1f} {y:.1f})">{glyphs[k % len(glyphs)]}</text>')
    out.append("</g>")
    return "".join(out)


def title_bg():
    w, h = 1920, 1080
    return doc(w, h, grime(w, h, 31, tiles=True, fade="cfade") + door_scene(w, h, 1360, 1.45))


def options_bg():
    w, h = 1920, 1080
    # Peephole view: fisheye circle onto a dim corridor, rest of frame black.
    body = grime(w, h, 41, freq=".01") + f"""
<svg width="{w}" height="{h}" viewBox="0 0 {w} {h}" xmlns="http://www.w3.org/2000/svg">
 <defs>
  <radialGradient id="eye" cx=".5" cy=".5" r=".5"><stop offset=".72" stop-color="#000" stop-opacity="0"/><stop offset="1" stop-color="#000" stop-opacity="1"/></radialGradient>
  <linearGradient id="hall" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#3a2f28"/><stop offset="1" stop-color="#120d0a"/></linearGradient>
  <clipPath id="pc"><circle cx="1400" cy="520" r="360"/></clipPath>
 </defs>
 <rect width="{w}" height="{h}" fill="#000" opacity=".55"/>
 <g clip-path="url(#pc)">
  <rect x="1040" y="160" width="720" height="720" fill="url(#hall)"/>
  <path d="M1040 160 L1340 450 L1460 450 L1760 160 Z" fill="#241c17"/>
  <path d="M1040 880 L1340 590 L1460 590 L1760 880 Z" fill="#1a1310"/>
  <path d="M1040 160 L1340 450 L1340 590 L1040 880 Z" fill="#2e241e"/>
  <path d="M1760 160 L1460 450 L1460 590 L1760 880 Z" fill="#2a211b"/>
  <rect x="1340" y="450" width="120" height="140" fill="#0b0807"/>
  <rect x="1385" y="480" width="30" height="110" fill="#060404"/>
  <circle cx="1400" cy="300" r="14" fill="#e9c38a" opacity=".55"/>
  <circle cx="1400" cy="520" r="360" fill="url(#eye)"/>
 </g>
 <circle cx="1400" cy="520" r="368" fill="none" stroke="#2a211c" stroke-width="16"/>
</svg>"""
    return doc(w, h, body)


def save_bg():
    w, h = 1920, 1080
    # Blurred red diary on a table under a lamp.
    body = grime(w, h, 51, freq=".01") + f"""
<svg width="{w}" height="{h}" viewBox="0 0 {w} {h}" xmlns="http://www.w3.org/2000/svg">
 <defs>
  <filter id="b"><feGaussianBlur stdDeviation="14"/></filter>
  <radialGradient id="lp" cx=".5" cy=".35" r=".6"><stop offset="0" stop-color="#e9b77a" stop-opacity=".3"/><stop offset="1" stop-color="#000" stop-opacity="0"/></radialGradient>
 </defs>
 <rect width="{w}" height="{h}" fill="url(#lp)"/>
 <g filter="url(#b)">
  <rect x="0" y="700" width="{w}" height="380" fill="#2a1d14"/>
  <g transform="rotate(-8 960 720)">
   <rect x="760" y="610" width="420" height="250" rx="8" fill="#7a1410"/>
   <rect x="770" y="620" width="400" height="230" rx="6" fill="#8f1a14"/>
   <rect x="1150" y="610" width="22" height="250" fill="#5c0f0b"/>
  </g>
  <rect x="1260" y="640" width="90" height="130" rx="10" fill="#cfc3a8" opacity=".5"/>
 </g>
 <rect width="{w}" height="{h}" fill="#000" opacity=".25"/>
</svg>"""
    return doc(w, h, body)


def save_overlay():
    w, h = 1920, 1080
    body = f"""
<svg width="{w}" height="{h}" viewBox="0 0 {w} {h}" xmlns="http://www.w3.org/2000/svg">
 <defs><filter id="gl"><feGaussianBlur stdDeviation="6" result="g"/><feMerge><feMergeNode in="g"/><feMergeNode in="SourceGraphic"/></feMerge></filter></defs>
 <g filter="url(#gl)">{ritual_circle(1420, 540, 380)}</g>
</svg>"""
    return doc(w, h, body, transparent=True)


def warning_bg():
    w, h = 1920, 1080
    return doc(w, h, grime(w, h, 61, freq=".009") + hole_scene(w, h, 1450, 540, 260))


def splash_4k():
    w, h = 3840, 2160
    body = grime(w, h, 71, freq=".004") + f"""
<svg width="{w}" height="{h}" viewBox="0 0 {w} {h}" xmlns="http://www.w3.org/2000/svg">{sh4_logo_svg(w/2, h/2 - 120, 2.9, seed=5)}</svg>"""
    return doc(w, h, body)


def logo_png():
    w, h = 1400, 361
    body = f'<svg width="{w}" height="{h}" viewBox="0 0 {w} {h}" xmlns="http://www.w3.org/2000/svg">{sh4_logo_svg(w/2, 122, 1.12, seed=7)}</svg>'
    return doc(w, h, body, transparent=True)


def installer_bg():
    w, h = 1080, 565
    return doc(w, h, grime(w, h, 81, freq=".012", fade="fade", tiles=True) + door_scene(w, h, 860, .62))


def icon_html():
    w = h = 256
    body = f"""
<svg width="{w}" height="{h}" viewBox="0 0 256 256" xmlns="http://www.w3.org/2000/svg">
 <rect x="8" y="8" width="240" height="240" rx="36" fill="#14100e" stroke="#3a2d26" stroke-width="6"/>
 <rect x="40" y="70" width="176" height="96" rx="8" fill="#8a7a5a"/>
 <text x="128" y="148" font-family='{FONT_SERIF}' font-size="76" text-anchor="middle" fill="#2b2117">302</text>
 {chain(26, 210, 230, 192, 9, w=24, h=13, color="#8d847c")}
</svg>"""
    return doc(w, h, body, transparent=True)


def render(name, html, w, h, dest, transparent=False):
    OUT.mkdir(exist_ok=True)
    src = OUT / f"{name}.html"
    src.write_text(html, encoding="utf-8")
    png = OUT / f"{name}.png"
    args = [EDGE, "--headless=new", "--disable-gpu", "--hide-scrollbars", "--allow-file-access-from-files",
            "--force-device-scale-factor=1",
            f"--window-size={w},{h}", f"--screenshot={png}", src.as_uri()]
    if transparent:
        args.insert(1, "--default-background-color=00000000")
    subprocess.run(args, check=True, capture_output=True, timeout=120)
    from PIL import Image
    im = Image.open(png)
    if im.size != (w, h):
        raise SystemExit(f"{name}: rendered {im.size}, expected {(w, h)}")
    dest.parent.mkdir(parents=True, exist_ok=True)
    if dest.suffix == ".jpg":
        im.convert("RGB").save(dest, quality=90)
    elif dest.suffix == ".ico":
        im.save(dest, sizes=[(16, 16), (32, 32), (48, 48), (64, 64), (256, 256)])
    else:
        (im if transparent else im.convert("RGB")).save(dest)
    print(dest)


if __name__ == "__main__":
    # render("title_bg", title_bg(), 1920, 1080, ASSETS / "title_bg.png")  # replaced by Draco's artwork
    # render("options_bg", options_bg(), 1920, 1080, ASSETS / "options_bg.png")  # replaced by Draco's artwork
    # render("save_bg", save_bg(), 1920, 1080, ASSETS / "save_bg.jpg")  # replaced by Draco's artwork
    render("save_overlay", save_overlay(), 1920, 1080, ASSETS / "save_overlay.png", transparent=True)
    # render("warning_bg", warning_bg(), 1920, 1080, ASSETS / "warning_bg.png")  # replaced by Draco's artwork
    render("splash_4k", splash_4k(), 3840, 2160, ASSETS / "sh4r_splash_4k.png")
    render("logo", logo_png(), 1400, 361, ASSETS / "sh4r_logo.png", transparent=True)
    render("installer_bg", installer_bg(), 1080, 565, INSTALLER / "installer_bg.jpg")
    render("installer_logo", logo_png(), 1400, 361, INSTALLER / "sh4r_logo.png", transparent=True)
    render("icon", icon_html(), 256, 256, INSTALLER / "sh4r.ico", transparent=True)
