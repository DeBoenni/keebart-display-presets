#!/usr/bin/env bash
# Verify OLED PoC files: strict compile, headless render, frame analysis.
#
#   bash docs/oled-poc/check.sh [file.c ...]      # no args = every designs/*/poc_*.c
#
# Needs gcc; on this machine gcc lives inside WSL:
#   wsl -d Debian -e bash /mnt/c/.../docs/oled-poc/check.sh docs/oled-poc/poc_x.c
#
# Per file it checks: strict build with the repo's flags, the animation-mode
# header line, ink coverage for both halves, frame-to-frame motion for
# `always`/`balanced` designs, writable static data (<= 2 KiB) and stack use
# (<= 1 KiB). Exit code 1 if any file fails.
set -u

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
root=$(cd "$here/../.." && pwd)
cd "$root" || exit 1

CFLAGS=(-std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -fstack-usage -I sdk)

if [ "$#" -gt 0 ]; then
    files=("$@")
else
    files=(docs/oled-poc/designs/*/poc_*.c)
fi

tmpd=$(mktemp -d)
trap 'rm -rf "$tmpd"' EXIT

analyze() {
    # analyze <label> <pbm> [<pbm-moved>]
    python3 - "$@" <<'PY'
import sys

def ink(path):
    data = open(path, "rb").read()
    # P4 header: magic, whitespace, "64 128", single whitespace, then pixels.
    i, fields = 2, []
    while len(fields) < 2:
        while data[i:i + 1].isspace():
            i += 1
        if data[i:i + 1] == b"#":
            while data[i:i + 1] not in (b"\n", b""):
                i += 1
            continue
        j = i
        while not data[j:j + 1].isspace():
            j += 1
        fields.append(int(data[i:j]))
        i = j
    i += 1
    w, h = fields
    body = data[i:]
    total = w * h
    # PBM: 1 = black. The harness paints lit pixels as white (bit 0), so ink = zero bits.
    black = sum(bin(b).count("1") for b in body[: (total + 7) // 8])
    return (total - black) / total, body

label = sys.argv[1]
ratio, body = ink(sys.argv[2])
notes = []
ok = True
if ratio < 0.010:
    notes.append("BLANK (%.2f%% ink)" % (ratio * 100))
    ok = False
elif ratio > 0.95:
    notes.append("FILLED (%.2f%% ink)" % (ratio * 100))
    ok = False
elif ratio > 0.70:
    notes.append("dense (%.2f%% ink)" % (ratio * 100))
if len(sys.argv) > 3:
    # Later frames come at +300 ms, +1.3 s and +4 s: a design that steps once
    # per second (clock, split-flap) is still animation, so the best horizon
    # wins instead of only the shortest one.
    horizons = ("300 ms", "1.3 s", "4 s")
    best, best_label = 0.0, horizons[0]
    for index, path in enumerate(sys.argv[3:]):
        _, body2 = ink(path)
        changed = sum(1 for a, b in zip(body, body2) if a != b)
        moved = changed / max(1, len(body))
        if moved > best:
            best, best_label = moved, horizons[min(index, len(horizons) - 1)]
    if best < 0.005:
        notes.append("STATIC (nothing changed within 4 s)")
        ok = False
    else:
        notes.append("moves %.2f%% / %s" % (best * 100, best_label))
print("    %-22s ink %5.2f%%  %s" % (label, ratio * 100, ", ".join(notes)))
sys.exit(0 if ok else 1)
PY
}

fail=0
for f in "${files[@]}"; do
    if [ ! -f "$f" ]; then
        echo "MISSING: $f"
        fail=1
        continue
    fi
    name=$(basename "$f")
    obj="$tmpd/${name%.c}.o"
    bin="$tmpd/${name%.c}"
    echo "== $name"

    head1=$(head -n 1 "$f" | tr -d '\r')
    mode=""
    case "$head1" in
        "// Animation: events"*)   mode=events ;;
        "// Animation: balanced"*) mode=balanced ;;
        "// Animation: always"*)   mode=always ;;
    esac
    if [ -z "$mode" ]; then
        echo "    FAIL header: first line must be one of '// Animation: events|balanced|always'"
        fail=1
        continue
    fi

    if ! gcc "${CFLAGS[@]}" -c "$f" -o "$obj" 2>"$tmpd/err"; then
        echo "    FAIL compile (strict flags):"
        sed 's/^/      /' "$tmpd/err"
        fail=1
        continue
    fi
    echo "    compile clean"

    data_bytes=$(size -A "$obj" | awk '$1==".data"||$1==".bss"{s+=$2} END{print s+0}')
    if [ "$data_bytes" -gt 2048 ]; then
        echo "    FAIL writable statics: ${data_bytes} bytes > 2048"
        fail=1
    else
        echo "    writable statics ${data_bytes} B / 2048"
    fi

    su="$tmpd/${name%.c}.su"
    if [ -f "$su" ]; then
        stack=$(awk 'NF>=2 && $2+0>m {m=$2+0} END{print m+0}' "$su")
        if [ "$stack" -gt 1024 ]; then
            echo "    FAIL stack: ${stack} B > 1024"
            fail=1
        else
            echo "    max stack ${stack} B / 1024"
        fi
    fi

    if ! gcc "${CFLAGS[@]}" docs/oled-poc/harness.c "$f" -o "$bin" 2>"$tmpd/err"; then
        echo "    FAIL link with harness:"
        sed 's/^/      /' "$tmpd/err"
        fail=1
        continue
    fi

    "$bin" "$tmpd/idle_l.pbm" 1 1000   0  0 7800 ""     BASE 0 0 42 31 2>/dev/null
    "$bin" "$tmpd/idle_r.pbm" 0 1000   0  0 7800 ""     BASE 0 0 42 31 2>/dev/null
    "$bin" "$tmpd/type_l.pbm" 1 8200  87  2 7800 ENTER  NAV  2 1 42 31 2>/dev/null
    "$bin" "$tmpd/type_r.pbm" 0 8200  87  2 7800 ENTER  NAV  2 1 42 31 2>/dev/null
    "$bin" "$tmpd/next_l.pbm" 1 8500  87  2 7800 ENTER  NAV  2 1 42 31 2>/dev/null
    "$bin" "$tmpd/next_r.pbm" 0 8500  87  2 7800 ENTER  NAV  2 1 42 31 2>/dev/null
    "$bin" "$tmpd/mid_l.pbm"  1 9500  87  2 7800 ENTER  NAV  2 1 42 31 2>/dev/null
    "$bin" "$tmpd/mid_r.pbm"  0 9500  87  2 7800 ENTER  NAV  2 1 42 31 2>/dev/null
    "$bin" "$tmpd/far_l.pbm"  1 12200 87  2 7800 ENTER  NAV  2 1 42 31 2>/dev/null
    "$bin" "$tmpd/far_r.pbm"  0 12200 87  2 7800 ENTER  NAV  2 1 42 31 2>/dev/null

    analyze "idle  left"  "$tmpd/idle_l.pbm" || fail=1
    analyze "idle  right" "$tmpd/idle_r.pbm" || fail=1
    analyze "typing left" "$tmpd/type_l.pbm" || fail=1
    analyze "typing right" "$tmpd/type_r.pbm" || fail=1
    motion_left=0
    motion_right=0
    if [ "$mode" = "events" ]; then
        echo "    (events mode: no motion expected)"
    else
        analyze "motion left"  "$tmpd/type_l.pbm" "$tmpd/next_l.pbm"                 "$tmpd/mid_l.pbm" "$tmpd/far_l.pbm" || motion_left=1
        analyze "motion right" "$tmpd/type_r.pbm" "$tmpd/next_r.pbm"                 "$tmpd/mid_r.pbm" "$tmpd/far_r.pbm" || motion_right=1
        # A design that keeps its own simulation state only advances inside one
        # process, so a frozen frame here may be the renderer's fault, not the
        # design's. sequence.c replays 12 frames in one process before failing.
        if [ "$motion_left" -ne 0 ] || [ "$motion_right" -ne 0 ]; then
            seq_ok=1
            if gcc "${CFLAGS[@]}" docs/oled-poc/sequence.c "$f" -o "$bin" 2>"$tmpd/err"; then
                for side in 1 0; do
                    line=$("$bin" "$side" 8200 300 12 87 2 7800 ENTER NAV 2 1 42 2>/dev/null |
                           tail -n 1)
                    echo "    sequence $([ "$side" = 1 ] && echo left || echo right)  $line"
                    moved=$(printf '%s' "$line" | sed -n 's/.*best_change=//p' | cut -d'%' -f1)
                    awk -v v="${moved:-0}" 'BEGIN{exit !(v + 0 >= 0.5)}' || seq_ok=0
                done
            else
                seq_ok=0
            fi
            if [ "$seq_ok" -ne 1 ]; then
                fail=1
            else
                echo "    (stateful: 12 frames in one process move)"
            fi
        fi
    fi
done

if [ "$fail" -ne 0 ]; then
    echo "RESULT: FAIL"
    exit 1
fi
echo "RESULT: PASS (${#files[@]} file(s))"
