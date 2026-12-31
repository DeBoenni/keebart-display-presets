#!/usr/bin/env python3
"""Regenerate the design index in CATALOG.md from the PoC files on disk.

    python index.py            # rewrite the generated block in CATALOG.md
    python index.py --check    # exit 1 if the block is stale

The folder is a shared design space: several sessions write `poc_*.c` files in
parallel under `designs/<family>/`, so the index is generated from the files
rather than hand-maintained.
Each row comes from the file itself — the `// Animation:` cadence on line 1 and
the `PoC n — "Name"` header line.
"""

import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
START = "<!-- BEGIN GENERATED INDEX -->"
END = "<!-- END GENERATED INDEX -->"
TAGLINE = re.compile(r'PoC\s*(\d*)\s*[\u2014-]\s*"([^"]+)"')
MODES = ("events", "balanced", "always")
CADENCE = re.compile(r"^(events?|balanced|always)\b[^-]{0,12}\b(mode|driven|animated|fps)", re.I)


def pick_sentence(text):
    """Prefer the sentence that describes the drawing over the one about cadence."""
    sentences = [s.strip() for s in re.split(r"(?<=\.)\s+", text) if s.strip()]
    for candidate in sentences:
        if "Left" in candidate:
            return candidate.rstrip(".")
    for candidate in sentences:
        if not CADENCE.match(candidate):
            return candidate.rstrip(".")
    return sentences[0].rstrip(".") if sentences else ""


def describe(path):
    lines = [line.rstrip("\r") for line in path.read_text(encoding="utf-8").splitlines()]
    first = lines[0] if lines else ""
    mode = first.split(":", 1)[1].strip() if first.startswith("// Animation:") else "?"
    name = re.sub(r"^poc_", "", path.stem).replace("_", " ")
    text = ""
    limit = min(len(lines), 18)
    for i in range(limit):
        found = TAGLINE.search(lines[i])
        if found:
            name = found.group(2)
            body = []
            for line in lines[i + 1 : limit]:
                stripped = line.lstrip(" *").strip()
                if stripped.startswith("*/"):
                    break
                if not stripped and not body:
                    continue
                if not stripped:
                    break
                body.append(stripped)
            text = " ".join(body)
            break
    sentence = pick_sentence(text)
    if len(sentence) > 120:
        sentence = sentence[:117].rstrip() + "..."
    return mode, name, sentence


def build_block(rows, orphans):
    lines = [START, ""]
    lines.append("| File | Mode | Design | What it shows |")
    lines.append("| --- | --- | --- | --- |")
    for mode, name, sentence, rel in rows:
        lines.append(f"| `{rel}` | `{mode}` | {name} | {sentence} |")
    lines.append("")
    counts = {mode: sum(1 for row in rows if row[0] == mode) for mode in MODES}
    other = sum(1 for row in rows if row[0] not in MODES)
    summary = f"{len(rows)} designs — " + ", ".join(
        f"{counts[mode]} `{mode}`" for mode in MODES
    )
    if other:
        summary += f", {other} with a non-standard first line"
    lines.append(summary + ".")
    if orphans:
        lines.append("")
        lines.append("First line is not `// Animation: events|balanced|always`: "
                     + ", ".join(f"`{rel}`" for rel in orphans) + ".")
    lines.append("")
    lines.append(END)
    return "\n".join(lines)


def main(argv):
    files = sorted((HERE / "designs").glob("*/poc_*.c"))
    rows, orphans = [], []
    for path in files:
        mode, name, sentence = describe(path)
        rel = path.relative_to(HERE).as_posix()
        if mode not in MODES:
            orphans.append(rel)
        rows.append((mode, name, sentence, rel))

    catalog = HERE / "CATALOG.md"
    text = catalog.read_text(encoding="utf-8")
    block = build_block(rows, orphans)
    if START in text and END in text:
        head, rest = text.split(START, 1)
        tail = rest.split(END, 1)[1]
        updated = head + block + tail
    else:
        updated = text.rstrip("\n") + "\n\n" + block + "\n"

    check = "--check" in argv
    if check:
        if updated != catalog.read_text(encoding="utf-8"):
            print("CATALOG.md index is stale — run: python index.py")
            return 1
        print(f"CATALOG.md index is current ({len(rows)} designs)")
        return 0
    updated = updated.replace("\r\n", "\n").replace("\n", "\r\n")
    catalog.write_text(updated, encoding="utf-8", newline="")
    print(f"CATALOG.md index rebuilt from {len(rows)} files")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
