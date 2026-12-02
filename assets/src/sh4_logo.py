"""Title logo shared by the README banner, in-game logo, installer and boot splash: the official
Silent Hill 4: The Room logo (sh4_logo_official.png; trademark of Konami, used to identify the game) with
a red REMASTER line in Cinzel (SIL OFL 1.1, assets/src/fonts). distress_defs() is the old lettering's filter.
"""
import pathlib

FONT = (pathlib.Path(__file__).resolve().parent / "fonts" / "Cinzel-Variable.ttf").as_uri()
ACC = "#c8191e"   # REMASTER: blood red
LOGO = (pathlib.Path(__file__).resolve().parent / "sh4_logo_official.png").as_uri()
LOGO_W, LOGO_H = 975, 190

FONT_CSS = f"@font-face{{font-family:SH4Logo;src:url('{FONT}');font-weight:400 900;}}"


def distress_defs(fid="erode", seed=3, scale=1.0):
    """SVG filter: horizontal scratch streaks + ragged edges, like the SH4 logo print."""
    return f"""
  <filter id="{fid}" x="-5%" y="-20%" width="110%" height="140%">
   <feTurbulence type="fractalNoise" baseFrequency="{0.004/scale:.4f} {0.35/scale:.3f}" numOctaves="2" seed="{seed}" result="streak"/>
   <feColorMatrix in="streak" type="matrix" values="0 0 0 0 0  0 0 0 0 0  0 0 0 0 0  0 0 0 -30 19.9" result="streakMask"/>
   <feTurbulence type="fractalNoise" baseFrequency="{0.9/scale:.3f}" numOctaves="2" seed="{seed+7}" result="grain"/>
   <feColorMatrix in="grain" type="matrix" values="0 0 0 0 0  0 0 0 0 0  0 0 0 0 0  0 0 0 -30 21.4" result="grainMask"/>
   <feComposite in="streakMask" in2="grainMask" operator="arithmetic" k1="1" result="mask"/>
   <feTurbulence type="fractalNoise" baseFrequency="{0.06/scale:.3f}" numOctaves="2" seed="{seed+3}" result="warp"/>
   <feDisplacementMap in="SourceGraphic" in2="warp" scale="{3.5*scale:.1f}" xChannelSelector="R" yChannelSelector="G" result="rough"/>
   <feComposite in="rough" in2="mask" operator="in" result="eroded"/>
   <feTurbulence type="fractalNoise" baseFrequency="{0.002/scale:.4f} {0.9/scale:.3f}" numOctaves="1" seed="{seed+11}" result="smear"/>
   <feColorMatrix in="smear" type="matrix" values="0 0 0 0 1  0 0 0 0 1  0 0 0 0 1  0 0 0 16 -12.2" result="smearA"/>
   <feGaussianBlur in="rough" stdDeviation="{9*scale:.1f} 0" result="spread"/>
   <feComposite in="spread" in2="smearA" operator="in" result="ink"/>
   <feComponentTransfer in="ink" result="inkb"><feFuncA type="linear" slope="1.2"/></feComponentTransfer>
   <feMerge><feMergeNode in="eroded"/><feMergeNode in="inkb"/></feMerge>
  </filter>"""


def logo_svg(cx, cy, size=1.0, sub="REMASTER", fid="erode", seed=3, shadow=True):
    """Official Silent Hill 4: The Room logo (sh4_logo_official.png, alpha from the white-on-black original)
    centred on (cx, cy - 12*size), 900*size wide, with the red REMASTER line under it. fid/seed/shadow are
    kept for callers of the old lettering and ignored."""
    s = size
    w = 900 * s
    h = w * LOGO_H / LOGO_W
    top = cy - 100 * s
    img = f'<image href="{LOGO}" x="{cx - w/2:.1f}" y="{top:.1f}" width="{w:.1f}" height="{h:.1f}"/>'
    subt = ""
    if sub:
        y3 = top + h + 52 * s
        subt = f"""
 <line x1="{cx - 330*s:.1f}" y1="{y3 - 9*s:.1f}" x2="{cx - 170*s:.1f}" y2="{y3 - 9*s:.1f}" stroke="{ACC}" stroke-width="{2.2*s:.1f}"/>
 <line x1="{cx + 170*s:.1f}" y1="{y3 - 9*s:.1f}" x2="{cx + 330*s:.1f}" y2="{y3 - 9*s:.1f}" stroke="{ACC}" stroke-width="{2.2*s:.1f}"/>
 <text x="{cx}" y="{y3:.1f}" text-anchor="middle" font-family="SH4Logo" font-weight="700" font-size="{28*s:.1f}"
  letter-spacing="{14*s:.1f}" fill="{ACC}">{sub}</text>"""
    return f"""
 {img}{subt}"""
