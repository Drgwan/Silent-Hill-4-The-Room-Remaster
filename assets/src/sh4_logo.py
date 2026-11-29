"""SH4-style title lettering shared by the README banner, in-game logo and splash.

The original Silent Hill 4 logo is set in a modified Lucian Std Bold (commercial).
We use Cinzel Black (SIL OFL 1.1, bundled in assets/src/fonts) as the closest free match,
in the same two-line, equal-width layout, with an eroded / streaked print texture.
"""
import pathlib

FONT = (pathlib.Path(__file__).resolve().parent / "fonts" / "Cinzel-Variable.ttf").as_uri()
ACC = "#e0673d"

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
    """Two-line SH4 lettering centred at (cx, cy). `size` = 1.0 -> 'SILENT HILL 4' ~ 900 px wide."""
    s = size
    w1 = 900 * s  # both lines forced to the same width, as in the original logo
    l1 = f'<text x="{cx}" y="{cy}" text-anchor="middle" font-family="SH4Logo" font-weight="900" ' \
         f'font-size="{118*s:.1f}" textLength="{w1:.1f}" lengthAdjust="spacingAndGlyphs">SILENT HILL 4</text>'
    l2 = f'<text x="{cx}" y="{cy + 112*s:.1f}" text-anchor="middle" font-family="SH4Logo" font-weight="900" ' \
         f'font-size="{118*s:.1f}" textLength="{w1*0.86:.1f}" lengthAdjust="spacing">THE ROOM</text>'
    sh = ""
    if shadow:
        sh = f'<g fill="#000" opacity=".75" filter="url(#{fid}-sh)" transform="translate({3*s:.1f} {4*s:.1f})">{l1}{l2}</g>'
    subt = ""
    if sub:
        y3 = cy + 112 * s + 62 * s
        subt = f"""
 <line x1="{cx - 330*s:.1f}" y1="{y3 - 9*s:.1f}" x2="{cx - 170*s:.1f}" y2="{y3 - 9*s:.1f}" stroke="{ACC}" stroke-width="{2.2*s:.1f}"/>
 <line x1="{cx + 170*s:.1f}" y1="{y3 - 9*s:.1f}" x2="{cx + 330*s:.1f}" y2="{y3 - 9*s:.1f}" stroke="{ACC}" stroke-width="{2.2*s:.1f}"/>
 <text x="{cx}" y="{y3:.1f}" text-anchor="middle" font-family="SH4Logo" font-weight="700" font-size="{28*s:.1f}"
  letter-spacing="{14*s:.1f}" fill="{ACC}">{sub}</text>"""
    return f"""
 <defs>{distress_defs(fid, seed, s)}
  <filter id="{fid}-sh"><feGaussianBlur stdDeviation="{6*s:.1f}"/></filter></defs>
 {sh}
 <g fill="#f3eee8" filter="url(#{fid})">{l1}{l2}</g>{subt}"""
