"""Creates the HTML version of documentation/*.md (opens with a double click, without internet).

Usage: pip install markdown ; python scripts/release/build_docs.py
"""
import re
import sys
from pathlib import Path

import markdown

DOCS = Path(__file__).resolve().parents[2] / "documentation"

PAGE = """<!DOCTYPE html>
<html lang="es">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{title}</title>
<style>
:root {{ color-scheme: light dark; --bg: #fff; --fg: #1f2530; --soft: #f1f4f8; --line: #d5dbe4; --link: #1f5fc4; }}
@media (prefers-color-scheme: dark) {{ :root {{ --bg: #15181e; --fg: #dde2ea; --soft: #20252e; --line: #363d49; --link: #7fb2ff; }} }}
body {{ background: var(--bg); color: var(--fg); font: 17px/1.6 "Segoe UI", system-ui, sans-serif; max-width: 860px; margin: 0 auto; padding: 32px 20px 80px; }}
h1, h2, h3 {{ line-height: 1.25; }}
h2 {{ margin-top: 2.2em; }}
a {{ color: var(--link); }}
img {{ max-width: 100%; border-radius: 6px; }}
table {{ border-collapse: collapse; width: 100%; margin: 1em 0; }}
th, td {{ border: 1px solid var(--line); padding: 7px 11px; text-align: left; vertical-align: top; }}
th {{ background: var(--soft); }}
code {{ background: var(--soft); border: 1px solid var(--line); border-radius: 4px; padding: 1px 5px; font-size: .88em; }}
pre {{ background: var(--soft); border: 1px solid var(--line); border-radius: 6px; padding: 12px 14px; overflow-x: auto; }}
pre code {{ background: none; border: 0; padding: 0; }}
hr {{ border: 0; border-top: 1px solid var(--line); margin: 2em 0; }}
</style>
</head>
<body>
{body}
</body>
</html>
"""


def slug(text, _separator):
    """Same anchors as GitHub, so the links of the .md work in both."""
    return re.sub(r"[^\w\- ]", "", text.strip().lower()).replace(" ", "-")


broken = 0
for md in sorted(DOCS.glob("*.md")):
    text = md.read_text(encoding="utf-8")
    body = markdown.markdown(
        text, extensions=["tables", "fenced_code", "toc", "sane_lists"], extension_configs={"toc": {"slugify": slug}}
    )
    body = re.sub(r'href="([^":]+)\.md(#[^"]*)?"', r'href="\1.html\2"', body)
    ids = set(re.findall(r'id="([^"]+)"', body))
    for link in re.findall(r'href="#([^"]+)"', body):
        if link not in ids:
            print(f"{md.name}: enlace roto #{link}")
            broken += 1
    for image in re.findall(r'src="([^"]+)"', body):
        if not (DOCS / image).exists():
            print(f"{md.name}: falta la imagen {image}")
            broken += 1
    title = re.search(r"^# (.+)$", text, re.M).group(1)
    md.with_suffix(".html").write_text(PAGE.format(title=title, body=body), encoding="utf-8", newline="\n")
    print("Creado", md.with_suffix(".html").name)
sys.exit(1 if broken else 0)
