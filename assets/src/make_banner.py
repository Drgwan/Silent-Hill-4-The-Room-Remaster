"""Quick preview renderer for the README banner (iterate on look before baking)."""
import pathlib
import subprocess
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from sh4_logo import FONT_CSS, logo_svg  # noqa: E402

HERE = pathlib.Path(__file__).resolve().parent
EDGE = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"


def banner_html(w=1920, h=620):
    bg = (HERE / "banner_bg.png").as_uri()
    return f"""<!doctype html><html><head><meta charset="utf-8"><style>{FONT_CSS}
*{{margin:0;padding:0}} html,body{{width:{w}px;height:{h}px;overflow:hidden;background:#000}}
.bg{{position:absolute;inset:0;background:url('{bg}') center/cover no-repeat}}
.dim{{position:absolute;inset:0;background:radial-gradient(ellipse 46% 38% at 50% 50%, rgba(0,0,0,.62), rgba(0,0,0,.18) 70%, rgba(0,0,0,0))}}
svg{{position:absolute;inset:0}}
</style></head><body><div class="bg"></div><div class="dim"></div>
<svg width="{w}" height="{h}" viewBox="0 0 {w} {h}" xmlns="http://www.w3.org/2000/svg">{logo_svg(w/2, h/2 - 40, 1.0)}</svg>
</body></html>"""


def render(html, w, h, png, transparent=False):
    out = HERE / "out"
    out.mkdir(exist_ok=True)
    src = out / (pathlib.Path(png).stem + ".html")
    src.write_text(html, encoding="utf-8")
    args = [EDGE, "--headless=new", "--disable-gpu", "--hide-scrollbars", "--allow-file-access-from-files",
            "--force-device-scale-factor=1", f"--window-size={w},{h}", f"--screenshot={png}", src.as_uri()]
    if transparent:
        args.insert(1, "--default-background-color=00000000")
    subprocess.run(args, check=True, capture_output=True, timeout=120)
    print(png)


if __name__ == "__main__":
    render(banner_html(), 1920, 620, str(HERE.parent / "sh4_remaster_logo.png"))
