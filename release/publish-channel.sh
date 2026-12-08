#!/usr/bin/env bash
# Lays out a release channel for the updater (src/osd/updater.h): one zip
# archive of an installation, the manifest that lists what is in it, and the
# manifest's signature, ready to upload to the GitHub release tagged
# channel-<channel>.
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
# KEISHO_RELEASE_LOOSE=1 also writes each file as an asset of its own, which
# is what the builds from before a release was one archive download. It is for
# the release that carries those builds over; release-ps5.sh sets it by what
# the channel has published.
#
# To publish, upload everything in the out folder to the release, replacing
# what is there. The manifest goes last: until it lands, users still see the
# previous release, whose archive is named by its build and so stays valid.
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
import datetime, hashlib, json, os, shutil, sys, zipfile
channel, platform, install, out, version, build, notes, manifest = sys.argv[1:9]
product = {"ps5": "PSModelX"}[platform]
loose = os.environ.get("KEISHO_RELEASE_LOOSE", "0") == "1"
files = []
for folder, _, names in os.walk(install):
    for name in names:
        full = os.path.join(folder, name)
        path = os.path.relpath(full, install).replace(os.sep, "/")
        if path.endswith((".prev", ".new", ".part", ".swap")):
            continue
        with open(full, "rb") as handle:
            digest = hashlib.sha512(handle.read()).hexdigest()
        entry = {"path": path, "size": os.path.getsize(full), "sha512": digest}
        if loose:
            # For the builds from before a release was one archive, which
            # fetch each file as its own asset, named by content.
            extension = os.path.splitext(name)[1]
            entry["asset"] = f"{platform}-{digest[:24]}{extension if extension.isascii() else ''}"
            shutil.copyfile(full, os.path.join(out, entry["asset"]))
        files.append(entry)
files.sort(key=lambda entry: entry["path"])

# The release itself: one zip, named by its build so that it never changes
# under a manifest that is still being read. Inside, the title's own folder,
# so that unpacking it by hand gives an installation too.
top = os.path.basename(os.path.normpath(install))
archive = f"{product}-{build}.zip"
with zipfile.ZipFile(os.path.join(out, archive), "w", zipfile.ZIP_DEFLATED, compresslevel=9) as packed:
    for entry in files:
        # No dates in it: the same build always packs to the same bytes, so a
        # release run twice names an archive that is already there.
        full = os.path.join(install, entry["path"])
        info = zipfile.ZipInfo(f"{top}/{entry['path']}", date_time=(1980, 1, 1, 0, 0, 0))
        info.compress_type = zipfile.ZIP_DEFLATED
        info.external_attr = (0o755 if os.access(full, os.X_OK) else 0o644) << 16
        with open(full, "rb") as handle:
            packed.writestr(info, handle.read(), compresslevel=9)
with open(os.path.join(out, archive), "rb") as handle:
    archive_digest = hashlib.sha512(handle.read()).hexdigest()
document = {
    "format": 1,
    "channel": channel,
    "platform": platform,
    "version": version,
    "build": build,
    "date": datetime.date.today().isoformat(),
    "notes": notes,
    "archive": {
        "asset": archive,
        "size": os.path.getsize(os.path.join(out, archive)),
        "sha512": archive_digest,
        "root": top + "/",
    },
    "files": files,
}
with open(manifest, "w", encoding="utf-8") as handle:
    json.dump(document, handle, indent=1, ensure_ascii=False)
    handle.write("\n")
print(f"{len(files)} files, {sum(entry['size'] for entry in files)} bytes, version {version}, build {build}")
print(f"{archive}: {document['archive']['size']} bytes" + (", with each file as an asset too" if loose else ""))
PY

"$sign" sign "$key" "$manifest" "$manifest.sig"
"$sign" verify "$root/src/osd/update_key.inc" "$manifest" "$manifest.sig" > /dev/null
echo "channel $channel for $platform is in $out"
