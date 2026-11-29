"""Generate README / announcement art (original artwork, no Konami assets).

Run:  .venv/Scripts/python assets/src/make_art.py
Writes HTML to assets/src/out/ and renders PNGs into assets/ with headless Edge.
"""
import pathlib
import subprocess

HERE = pathlib.Path(__file__).resolve().parent
ASSETS = HERE.parent
OUT = HERE / "out"
EDGE = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
CSS = (HERE / "_base.html").read_text(encoding="utf-8").split("<style>")[1].split("</style>")[0]

NAME = "SILENT HILL 4: THE ROOM &middot; REMASTER"

# Grimy wall texture: fractal noise tinted rust/brown, plus tile grout lines.
GRIME = """
<svg class="bg" width="{w}" height="{h}" style="position:absolute;inset:0" xmlns="http://www.w3.org/2000/svg">
 <defs>
  <filter id="n" x="0" y="0" width="100%" height="100%">
   <feTurbulence type="fractalNoise" baseFrequency="{freq}" numOctaves="5" seed="{seed}"/>
   <feColorMatrix values="0 0 0 0 .32  0 0 0 0 .16  0 0 0 0 .09  0 0 0 {alpha} -.18"/>
  </filter>
  <pattern id="tiles" width="64" height="64" patternUnits="userSpaceOnUse">
   <rect width="64" height="64" fill="none" stroke="#000" stroke-opacity=".55" stroke-width="3"/>
  </pattern>
  <radialGradient id="cfade" cx=".5" cy=".5" r=".6">
   <stop offset="0" stop-color="#0b0908" stop-opacity=".55"/>
   <stop offset="1" stop-color="#0b0908" stop-opacity=".9"/>
  </radialGradient>
  <linearGradient id="fade" x1="0" x2="1">
   <stop offset="0" stop-color="#0b0908" stop-opacity=".97"/>
   <stop offset=".55" stop-color="#0b0908" stop-opacity=".80"/>
   <stop offset="1" stop-color="#0b0908" stop-opacity=".25"/>
  </linearGradient>
  <radialGradient id="vig" cx=".7" cy=".45" r=".85">
   <stop offset=".45" stop-color="#000" stop-opacity="0"/>
   <stop offset="1" stop-color="#000" stop-opacity=".85"/>
  </radialGradient>
 </defs>
 <rect width="{w}" height="{h}" fill="#1a1210"/>
 <rect width="{w}" height="{h}" filter="url(#n)"/>
 {tiles}
 <rect width="{w}" height="{h}" fill="url(#{fadeid})"/>
 <rect width="{w}" height="{h}" fill="url(#vig)"/>
</svg>"""


def chain(x0, y0, x1, y1, n, w=26, h=15, color="#6d6560"):
    """Row of interlocking oval links from (x0,y0) to (x1,y1)."""
    import math
    ang = math.degrees(math.atan2(y1 - y0, x1 - x0))
    links = []
    for i in range(n):
        t = i / (n - 1)
        x, y = x0 + (x1 - x0) * t, y0 + (y1 - y0) * t
        rot = ang + (90 if i % 2 else 0)
        rx, ry = (w / 2, h / 2) if i % 2 == 0 else (w / 2, h / 4)
        links.append(
            f'<ellipse cx="{x:.1f}" cy="{y:.1f}" rx="{rx}" ry="{ry}" transform="rotate({rot:.1f} {x:.1f} {y:.1f})" '
            f'fill="none" stroke="{color}" stroke-width="5"/>'
            f'<ellipse cx="{x:.1f}" cy="{y:.1f}" rx="{rx}" ry="{ry}" transform="rotate({rot:.1f} {x:.1f} {y:.1f})" '
            f'fill="none" stroke="#a39a92" stroke-opacity=".35" stroke-width="1.5"/>'
        )
    return "".join(links)


DOOR = f"""
<svg class="art" viewBox="0 0 520 675" xmlns="http://www.w3.org/2000/svg">
 <defs>
  <filter id="dn"><feTurbulence type="fractalNoise" baseFrequency=".9" numOctaves="3" seed="7"/>
   <feColorMatrix values="0 0 0 0 .05 0 0 0 0 .03 0 0 0 0 .02 0 0 0 .55 0"/></filter>
  <filter id="rust"><feTurbulence type="fractalNoise" baseFrequency=".035" numOctaves="4" seed="11"/>
   <feColorMatrix values="0 0 0 0 .45 0 0 0 0 .12 0 0 0 0 .05 0 0 0 1.6 -.75"/></filter>
  <linearGradient id="door" x1="0" x2="1"><stop offset="0" stop-color="#3b3430"/><stop offset=".5" stop-color="#4a423c"/><stop offset="1" stop-color="#2c2623"/></linearGradient>
  <radialGradient id="glow" cx=".5" cy=".3" r=".6"><stop offset="0" stop-color="#e0673d" stop-opacity=".18"/><stop offset="1" stop-color="#e0673d" stop-opacity="0"/></radialGradient>
  <clipPath id="dc"><rect x="120" y="70" width="290" height="560"/></clipPath>
 </defs>
 <rect x="0" y="0" width="520" height="675" fill="url(#glow)"/>
 <rect x="104" y="56" width="322" height="590" fill="#15100e" stroke="#2a221e" stroke-width="4"/>
 <rect x="120" y="70" width="290" height="576" fill="url(#door)"/>
 <g clip-path="url(#dc)"><rect x="120" y="70" width="290" height="576" filter="url(#rust)"/>
  <rect x="120" y="70" width="290" height="576" filter="url(#dn)"/></g>
 <rect x="148" y="104" width="234" height="210" fill="none" stroke="#211b18" stroke-width="5" opacity=".7"/>
 <rect x="148" y="350" width="234" height="250" fill="none" stroke="#211b18" stroke-width="5" opacity=".7"/>
 <rect x="226" y="132" width="78" height="34" rx="3" fill="#8a7a5a" opacity=".85"/>
 <text x="265" y="158" font-family="Georgia,serif" font-size="25" text-anchor="middle" fill="#2b2117">302</text>
 <circle cx="265" cy="214" r="6" fill="#0d0a09" stroke="#7d7365" stroke-width="2"/>
 <circle cx="378" cy="360" r="11" fill="#8c8170"/><rect x="352" y="355" width="30" height="10" rx="4" fill="#8c8170"/>
 {chain(110, 250, 420, 470, 17)}
 {chain(110, 470, 420, 250, 17)}
 {chain(115, 360, 425, 362, 16, color="#5e5752")}
 <rect x="236" y="330" width="58" height="66" rx="6" fill="#4b443d" stroke="#2c2622" stroke-width="3"/>
 <path d="M247 330 v-22 a18 18 0 0 1 36 0 v22" fill="none" stroke="#6f665e" stroke-width="8"/>
 <circle cx="265" cy="360" r="6" fill="#1a1512"/><rect x="262" y="362" width="6" height="16" fill="#1a1512"/>
 <text x="214" y="560" font-family="Georgia,serif" font-size="22" fill="#7d1c14" opacity=".8" transform="rotate(-6 214 560)">21121</text>
</svg>"""

HOLE = """
<svg class="art" viewBox="0 0 520 675" xmlns="http://www.w3.org/2000/svg">
 <defs>
  <radialGradient id="hole" cx=".5" cy=".5" r=".5"><stop offset="0" stop-color="#ff7a3c"/><stop offset=".25" stop-color="#c0301a"/>
   <stop offset=".6" stop-color="#3a0905"/><stop offset="1" stop-color="#050202"/></radialGradient>
  <radialGradient id="halo" cx=".5" cy=".5" r=".5"><stop offset="0" stop-color="#d23a1e" stop-opacity=".45"/><stop offset="1" stop-color="#d23a1e" stop-opacity="0"/></radialGradient>
  <filter id="rough"><feTurbulence type="fractalNoise" baseFrequency=".05" numOctaves="3" seed="4"/><feDisplacementMap in="SourceGraphic" scale="38"/></filter>
  <filter id="soft"><feGaussianBlur stdDeviation="2"/></filter>
 </defs>
 <circle cx="290" cy="330" r="250" fill="url(#halo)"/>
 <g filter="url(#rough)">
  <circle cx="290" cy="330" r="150" fill="#120806" stroke="#2b1a14" stroke-width="16"/>
  <circle cx="290" cy="330" r="128" fill="url(#hole)"/>
 </g>
 <g stroke="#1a0f0b" stroke-width="3" fill="none" filter="url(#soft)" opacity=".9">
  <path d="M150 260 L90 230 L40 250"/><path d="M160 410 L100 450 L60 520"/><path d="M420 240 L470 190 L515 180"/>
  <path d="M430 420 L480 470 L500 560"/><path d="M290 175 L300 110 L280 40"/><path d="M285 485 L270 560 L290 640"/>
 </g>
 <g font-family="Georgia,serif" fill="#a8261a" opacity=".55">
  <text x="70" y="150" font-size="28" transform="rotate(-8 70 150)">RECEIVER OF WISDOM</text>
  <text x="230" y="590" font-size="24" transform="rotate(5 230 590)">21 SACRAMENTS</text>
 </g>
</svg>"""


def page(n, tag, title, sub, items, art, seed, freq, tiles, photo=None):
    title_lines = title.count("<br>") + 1 + (1 if len(title) > 44 and "<br>" not in title else 0)
    sub_top = 80 + title_lines * 45 + 10
    rule_top = sub_top + (sub.count("<br>") + 2) * 23 + 14
    list_top = rule_top + 26
    li = "".join(f'<div class="item"><b>{b}</b><span>{s}</span></div>' for b, s in items)
    grime = GRIME.format(w=1200, h=675, fadeid="fade", freq=freq, seed=seed, alpha=1.4,
                         tiles='<rect width="1200" height="675" fill="url(#tiles)"/>' if tiles else "")
    if photo:
        grime, art = f'<div class="photo" style="background-image:url(\'{(HERE / photo).as_uri()}\')"></div><div class="shade"></div>', ""
    return f"""<!doctype html><html><head><meta charset="utf-8"><style>{CSS}</style></head><body>
{grime}{art}
<div class="top"><div class="tag">{NAME} &middot; {tag}</div><div class="pg">0{n} / 02</div></div>
<h1>{title}</h1>
<div class="sub" style="top:{sub_top}px">{sub}</div>
<div class="rule" style="top:{rule_top}px"></div>
<div class="list" style="top:{list_top}px">{li}</div>
<div class="foot">{NAME} &middot; PART {n} OF 2</div>
</body></html>"""


PAGES = {
    "announcement_page1": page(
        1, "IN DEVELOPMENT",
        "Silent Hill 4: The Room,<br>rebuilt for modern PCs.",
        "a native x64 + DirectX 12 rebuild of the 2004 PC version, with everything it was missing.<br>"
        "work in progress &mdash; follow the repo for releases.",
        [("Up to 4K &amp; Unlocked FPS", "smooth high-refresh gameplay with SH4's 30 Hz game logic properly decoupled."),
         ("DLSS, DLAA, Frame Gen &amp; AA", "native NVIDIA Reflex, Frame Generation, DLSS/DLAA, FSR, and anti-aliasing options."),
         ("Optional Over-the-Shoulder Camera", "toggle it anytime to experience The Room from a whole new perspective."),
         ("Reworked Graphics &amp; Lighting", "modern DirectX 12 renderer with cleaner lighting, post-processing, and sharp visuals.")],
        DOOR, 3, ".012", True, photo="page1_bg.jpg"),
    "announcement_page2": page(
        2, "FEATURES",
        "Play it modern, or keep it classic.",
        "built so you can jump straight in without fighting a 20-year-old PC port<br>or stacking five different mods just to get it running.",
        [("Optional Modern UI &amp; Classic Mode", "redone borderless menus and HD screens, or switch back to the original 2004 UI anytime."),
         ("Native Controller Support", "plug-and-play Xbox, PlayStation, and KB/M support with live button prompts."),
         ("No More Old PC Port Bugs", "missing hauntings, dead triggers, stretched menus, and crashes &mdash; all taken care of."),
         ("100% Original Game Intact", "runs off your own PC copy of SH4, keeping every room, puzzle, cutscene, and save file.")],
        HOLE, 9, ".02", False, photo="page2_bg.jpg"),
}

LOGO = f"""<!doctype html><html><head><meta charset="utf-8"><style>
*{{margin:0;padding:0;box-sizing:border-box}}
html,body{{width:1400px;height:360px;background:#0b0908;overflow:hidden}}
.w{{position:absolute;inset:0;display:flex;flex-direction:column;align-items:center;justify-content:center;color:#f1ebe4}}
.a{{font-family:Cambria,"Times New Roman",serif;font-size:96px;letter-spacing:14px;font-weight:400}}
.b{{display:flex;align-items:center;gap:26px;margin-top:6px;font-family:"Segoe UI",Arial,sans-serif;font-size:30px;letter-spacing:12px;color:#d8cfc6}}
.b i{{width:120px;height:2px;background:#e0673d;display:block}}
.c{{margin-top:14px;font-family:"Segoe UI",Arial,sans-serif;font-size:22px;letter-spacing:16px;color:#e0673d;font-weight:600}}
</style></head><body>
{GRIME.format(w=1400, h=360, fadeid="cfade", freq=".015", seed=21, alpha=1.2, tiles="")}
<div class="w"><div class="a">SILENT HILL 4</div><div class="b"><i></i>THE ROOM<i></i></div><div class="c">REMASTER</div></div>
</body></html>"""


def render(name, html, w, h):
    OUT.mkdir(exist_ok=True)
    src = OUT / f"{name}.html"
    src.write_text(html, encoding="utf-8")
    png = ASSETS / f"{name}.png"
    subprocess.run([EDGE, "--headless=new", "--disable-gpu", "--hide-scrollbars", "--allow-file-access-from-files",
                    "--force-device-scale-factor=1",
                    f"--window-size={w},{h}", f"--screenshot={png}", src.as_uri()],
                   check=True, capture_output=True, timeout=60)
    print(png)


if __name__ == "__main__":
    for k, v in PAGES.items():
        render(k, v, 1200, 675)
    # README banner is produced by make_banner.py
