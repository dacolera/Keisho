#!/usr/bin/env bash
# Lays out a release channel for Keisho's updater (src/osd/updater.h): the
# manifest of an installation, its signature and one asset per file, ready to
# upload to the GitHub release tagged channel-<channel>.
#
#   release/publish-channel.sh <channel> <platform> <install folder> <out folder> [notes]
#
#   channel         stable, experimental or dev
#   platform        ps5
#   install folder  what a user has installed, e.g. build-ps5-title/dist/PPSA99640
#   out folder      where the assets are written (emptied first)
#
# The signing key is read from $KEISHO_UPDATE_KEY (default
# ~/.config/keisho-release/update.key). The build identifier is read out
# of the executable itself (the "keisho-build:"
# marker the build compiles in), so the manifest always names the program it
# ships. A build of uncommitted changes is refused unless
# KEISHO_UPDATE_ALLOW_DIRTY=1, which is for trying a channel on one's own
# machine.
#
# To publish, upload everything in the out folder to the release, replacing
# what is there. The manifest goes last: until it lands, users still see the
# previous release, whose assets are named by content and so stay valid.
#   gh release upload channel-<channel> <out folder>/* --clobber
set -euo pipefail

channel=${1:?channel}
platform=${2:?platform}
install=${3:?install folder}
out=${4:?out folder}
notes=${5:-}
key=${KEISHO_UPDATE_KEY:-$HOME/.config/keisho-release/update.key}
root=$(cd "$(dirname "$0")/.." && pwd)

case $channel in stable | experimental | dev) ;; *) echo "unknown channel: $channel" >&2; exit 2 ;; esac
[[ -d $install ]] || { echo "no such folder: $install" >&2; exit 2; }
[[ -f $key ]] || { echo "no signing key at $key" >&2; exit 2; }

case $platform in
    ps5) executable=eboot.bin ;;
    *) echo "unknown platform: $platform" >&2; exit 2 ;;
esac
[[ -f $install/$executable ]] || { echo "no $executable in $install" >&2; exit 2; }

build=$(LC_ALL=C grep -a -o 'keisho-build:[0-9A-Za-z._-]*' "$install/$executable" | head -1 | cut -d: -f2)
# The product's version is the release tag the build descends from.
version=$(sed -E 's/^v//; s/-[0-9]+-g[0-9a-f]+(-dirty)?$//' <<< "$build")
[[ -n $build ]] || { echo "$executable carries no build identifier" >&2; exit 2; }
case $build in
    *-dirty | unknown)
        [[ ${KEISHO_UPDATE_ALLOW_DIRTY:-0} == 1 ]] ||
            { echo "$executable was built from uncommitted changes ($build); a release is built from a commit" >&2; exit 2; }
        ;;
esac

rm -rf "$out"
mkdir -p "$out"
sign=$(mktemp -d)/keisho-sign
cc -O2 -I"$root/3rdparty/tweetnacl" "$root/release/keisho-sign.c" \
    "$root/3rdparty/tweetnacl/tweetnacl.c" -o "$sign"

manifest="$out/manifest-$platform.json"
python3 - "$channel" "$platform" "$install" "$out" "$version" "$build" "$notes" "$manifest" <<'PY'
import datetime, hashlib, json, os, shutil, sys
channel, platform, install, out, version, build, notes, manifest = sys.argv[1:9]
files = []
for folder, _, names in os.walk(install):
    for name in names:
        full = os.path.join(folder, name)
        path = os.path.relpath(full, install).replace(os.sep, "/")
        if path.endswith((".prev", ".new", ".part", ".swap")):
            continue
        with open(full, "rb") as handle:
            digest = hashlib.sha512(handle.read()).hexdigest()
        # Named by content: an asset never changes under a manifest that is
        # still being read, and an unchanged file is not uploaded twice.
        extension = os.path.splitext(name)[1]
        asset = f"{platform}-{digest[:24]}{extension if extension.isascii() else ''}"
        shutil.copyfile(full, os.path.join(out, asset))
        files.append({"path": path, "asset": asset, "size": os.path.getsize(full), "sha512": digest})
files.sort(key=lambda entry: entry["path"])
document = {
    "format": 1,
    "channel": channel,
    "platform": platform,
    "version": version,
    "build": build,
    "date": datetime.date.today().isoformat(),
    "notes": notes,
    "files": files,
}
with open(manifest, "w", encoding="utf-8") as handle:
    json.dump(document, handle, indent=1, ensure_ascii=False)
    handle.write("\n")
print(f"{len(files)} files, {sum(entry['size'] for entry in files)} bytes, version {version}, build {build}")
PY

"$sign" sign "$key" "$manifest" "$manifest.sig"
"$sign" verify "$root/src/osd/update_key.inc" "$manifest" "$manifest.sig" > /dev/null
echo "channel $channel for $platform is in $out"
