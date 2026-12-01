#!/usr/bin/env bash
# Builds Keisho's PS5 title folder into a fake package (fPKG) that kstuff
# installs and launches, with the ffpfsc-pkg-tool of PS5 UltraPack
# (knutwurst/ps5-ultrapack, GPL-3.0-or-later), which carries drakmor's
# LibProsperoPkg 1.2.0 and the fixes a retail console needs to mount it.
#
#   ps5/pkg/make-pkg.sh <title folder> <output folder>
#
# PKG_TOOL: the built ffpfsc-pkg-tool
#   (default: ~/Applications/ps5-dev/ps5-ultrapack/out/ffpfsc-pkg-tool).
# PKG_TITLE_ID: the package's title id (default PPSA99641). It differs from
#   the ShadowMountPlus folder's PPSA99640, so both can be installed at once:
#   with the same id the folder's mount wins and the package never runs.
#
# The title folder is staged with its param.json rewritten for that id; the
# modules link-title.sh signed are packed as they are.
set -euo pipefail

[ $# -eq 2 ] || { echo "usage: $0 <title folder> <output folder>" >&2; exit 2; }
title_dir="$(readlink -f "$1")"
mkdir -p "$2"
out_dir="$(readlink -f "$2")"
tool="${PKG_TOOL:-$HOME/Applications/ps5-dev/ps5-ultrapack/out/ffpfsc-pkg-tool}"
title_id="${PKG_TITLE_ID:-PPSA99641}"

[ -f "$title_dir/eboot.bin" ] && [ -f "$title_dir/sce_sys/param.json" ] ||
    { echo "$title_dir is not a title folder (eboot.bin, sce_sys/param.json)" >&2; exit 1; }
[ -x "$tool" ] || { echo "ffpfsc-pkg-tool not found at $tool (set PKG_TOOL)" >&2; exit 1; }

# Stage: hard links where the files allow, param.json rewritten.
stage="$out_dir/.stage/$title_id"
rm -rf "$out_dir/.stage"
mkdir -p "$stage"
cp -al "$title_dir/." "$stage/" 2>/dev/null || cp -a "$title_dir/." "$stage/"
rm -f "$stage/sce_sys/param.json"
read -r content_id title version < <(python3 - "$title_dir/sce_sys/param.json" "$stage/sce_sys/param.json" "$title_id" <<'EOF'
import json, sys
src, dst, tid = sys.argv[1:4]
p = json.load(open(src))
old = p["titleId"]
p["titleId"] = tid
p["conceptId"] = tid[4:]
p["contentId"] = p["contentId"].replace(old, tid)
json.dump(p, open(dst, "w"), indent=2, ensure_ascii=False)
title = p["localizedParameters"]["en-US"]["titleName"].replace(" ", "_")
print(p["contentId"], title, p.get("contentVersion", "01.000.000"))
EOF
)

rm -f "$out_dir"/*.pkg
"$tool" build "$stage" "$out_dir" --content-id "$content_id" --title-id "$title_id" \
    --title "${title//_/ }" --version "$version" --temp "$out_dir/.stage" 2>&1 |
    grep -v -E '^\[progress\]|^  \[\+[0-9:.]+\] .*[0-9]+% \(' || true
rm -rf "$out_dir/.stage"
pkg=$(ls "$out_dir"/*.pkg 2>/dev/null | head -1)
[ -n "$pkg" ] || { echo "no package was written" >&2; exit 1; }
"$tool" validate "$pkg" 2>&1 | tail -3
echo "==> $pkg"
