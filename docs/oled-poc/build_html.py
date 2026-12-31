#!/usr/bin/env python3
"""Render a standalone HTML preview for every PoC design file.

    python build_html.py              # render all designs
    python build_html.py dune         # render only files matching "dune"
    python build_html.py --force      # re-render even if HTML is newer

Finds every `poc_*.c` under `designs/<category>/` and runs:

    preview.py --display oled --preset <file> --build-html html/<category>/<name>.html

where `<name>` is the file stem with the `poc_` prefix stripped
(`poc_campfire.c` -> `html/ambient/campfire.html`). The HTML output
mirrors the category directory structure. Requires clang with wasm-ld
for the WebAssembly build (set WASM_CC to override).
"""

import argparse
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
DESIGNS_DIR = HERE / "designs"
HTML_DIR = HERE / "html"
PREVIEW = ROOT / "preview.py"


def find_designs(pattern: str | None) -> list[tuple[Path, str]]:
    """All poc_*.c files under designs/, returns (file, category) tuples."""
    results = []
    for c_file in sorted(DESIGNS_DIR.rglob("poc_*.c")):
        category = c_file.parent.name
        if pattern and pattern not in c_file.stem:
            continue
        results.append((c_file, category))
    return results


def html_name(c_file: Path) -> str:
    """poc_campfire.c -> campfire.html (strip poc_ prefix)."""
    stem = c_file.stem
    if stem.startswith("poc_"):
        stem = stem[4:]
    return f"{stem}.html"


def render(c_file: Path, category: str, force: bool) -> bool:
    """Render one design to HTML. Returns True on success."""
    out_dir = HTML_DIR / category
    out_dir.mkdir(parents=True, exist_ok=True)
    out = out_dir / html_name(c_file)

    if not force and out.exists() and out.stat().st_mtime >= c_file.stat().st_mtime:
        print(f"  skip  {category}/{c_file.name} (up to date)")
        return True

    cmd = [
        sys.executable,
        str(PREVIEW),
        "--display", "oled",
        "--preset", str(c_file),
        "--build-html", str(out),
    ]
    result = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    if result.returncode != 0:
        print(f"  FAIL  {category}/{c_file.name}")
        stderr = result.stderr.strip().splitlines()
        for line in stderr[-5:]:
            print(f"        {line}")
        return False
    print(f"  ok    {category}/{c_file.name} -> html/{category}/{out.name}")
    return True


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pattern", nargs="?", default=None,
                        help="Only render files whose name contains this substring")
    parser.add_argument("--force", action="store_true",
                        help="Re-render even when the HTML is newer than the source")
    args = parser.parse_args()

    designs = find_designs(args.pattern)
    if not designs:
        print("No poc_*.c files found under designs/.")
        return 1

    # Group by category for readable output
    by_category: dict[str, list[Path]] = {}
    for c_file, category in designs:
        by_category.setdefault(category, []).append(c_file)

    total = len(designs)
    print(f"Rendering {total} design(s) in {len(by_category)} categories -> {HTML_DIR}")

    failed = 0
    for category in sorted(by_category.keys()):
        files = by_category[category]
        print(f"\n## {category} ({len(files)})")
        for c_file in files:
            if not render(c_file, category, args.force):
                failed += 1

    print(f"\n{total - failed}/{total} rendered, {failed} failed.")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
