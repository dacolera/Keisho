#!/usr/bin/env bash
# Builds the PS5 title from a channel's branch and publishes it to that
# channel's GitHub release, where the updater (src/osd/updater.h) finds it.
#
#   release/release-ps5.sh <channel> [notes]
#
#   channel   stable        built from the branch stable
#             experimental  built from the branch experimental
#             dev           built from the branch main
#
# What is built is what is on GitHub: the branch must be pushed and the local
# copy must match it, or the release is refused. Each channel has a checkout of
# its own (a git worktree under $KEISHO_CHANNELS_DIR), so releasing never
# touches the tree being worked in and its build is incremental.
#
# The machine's own paths come from ~/.config/keisho-release/ps5.env (or the
# file named by $KEISHO_RELEASE_ENV), a shell file setting:
#
#   KEISHO_PS5_TOOLCHAIN    the PS5 payload SDK's toolchain/prospero.cmake
#   KEISHO_PS5_RADV_DIR     PS5_Vulkan's radv-release directory
#   KEISHO_PS5_VULKAN_DIR   the PS5_Vulkan checkout
#   KEISHO_PS5_RUN          optional: a command the build runs under, such as
#                           a wrapper that enters the build container
#   KEISHO_PS5_FLYCAST_LD   optional: the GNU ld for the static Flycast core
#                           (default /usr/bin/ld.bfd)
#   KEISHO_REPO             optional: owner/name on GitHub (default: origin's)
#   KEISHO_CHANNELS_DIR     optional: where the channel checkouts live
#                           (default: Keisho-channels beside this checkout)
#
# The signing key is as for publish-channel.sh. KEISHO_RELEASE_UPLOAD=0 stops
# after laying the channel out, to look at it before anything is sent.
#
# Needs git, cmake, ninja, python3, cc and the GitHub CLI (gh), signed in.
set -euo pipefail

channel=${1:?channel: stable, experimental or dev}
notes=${2:-}
case $channel in
    stable) branch=stable ;;
    experimental) branch=experimental ;;
    dev) branch=main ;;
    *) echo "unknown channel: $channel" >&2; exit 2 ;;
esac

here=$(cd "$(dirname "$0")/.." && pwd)
main_checkout=$(cd "$(git -C "$here" rev-parse --git-common-dir)/.." && pwd)
env_file=${KEISHO_RELEASE_ENV:-$HOME/.config/keisho-release/ps5.env}
[[ -f $env_file ]] || { echo "no build settings at $env_file (see the head of this script)" >&2; exit 2; }
# shellcheck source=/dev/null
source "$env_file"
: "${KEISHO_PS5_TOOLCHAIN:?set in $env_file}" "${KEISHO_PS5_RADV_DIR:?set in $env_file}" "${KEISHO_PS5_VULKAN_DIR:?set in $env_file}"
run=${KEISHO_PS5_RUN:-}
channels=${KEISHO_CHANNELS_DIR:-$(dirname "$main_checkout")/Keisho-channels}
tree=$channels/$channel
tag=channel-$channel
repo=${KEISHO_REPO:-$(git -C "$here" remote get-url origin | sed -E 's#^(git@github\.com:|https://github\.com/)##; s#\.git$##')}

say() { printf '== %s\n' "$*"; }

# --- the channel's checkout, at what GitHub has -----------------------------
git -C "$main_checkout" fetch --quiet origin
git -C "$main_checkout" rev-parse --verify --quiet "origin/$branch" > /dev/null ||
    { echo "origin has no branch $branch: push it first" >&2; exit 2; }
if [[ ! -d $tree ]]; then
    mkdir -p "$channels"
    if git -C "$main_checkout" rev-parse --verify --quiet "refs/heads/$branch" > /dev/null; then
        git -C "$main_checkout" worktree add --quiet "$tree" "$branch"
    else
        git -C "$main_checkout" worktree add --quiet -b "$branch" "$tree" "origin/$branch"
    fi
fi
[[ $(git -C "$tree" branch --show-current) == "$branch" ]] ||
    { echo "$tree is not on $branch" >&2; exit 2; }
[[ -z $(git -C "$tree" status --porcelain --untracked-files=no) ]] ||
    { echo "$tree has uncommitted changes" >&2; exit 2; }
git -C "$tree" merge --quiet --ff-only "origin/$branch" ||
    { echo "$branch here and on origin have diverged" >&2; exit 2; }
[[ $(git -C "$tree" rev-parse HEAD) == $(git -C "$tree" rev-parse "origin/$branch") ]] ||
    { echo "$branch has commits that are not on origin: push them first" >&2; exit 2; }
commit=$(git -C "$tree" rev-parse HEAD)
say "$channel: $branch at $(git -C "$tree" describe --always --abbrev=12)"

# Submodules, borrowing objects from the main checkout's where it has them.
while read -r _ path; do
    reference=()
    [[ -e $main_checkout/$path/.git ]] && reference=(--reference "$main_checkout/$path")
    git -C "$tree" submodule update --quiet --init "${reference[@]}" "$path"
done < <(git -C "$tree" config -f .gitmodules --get-regexp '\.path$')

# --- build ------------------------------------------------------------------
build=$tree/build-ps5-release
options=(
    -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_SCAN_FOR_MODULES=OFF
    "-DCMAKE_TOOLCHAIN_FILE=$KEISHO_PS5_TOOLCHAIN"
    -DSM2_PS5_TITLE=ON "-DSM2_PS5_RADV_DIR=$KEISHO_PS5_RADV_DIR" "-DSM2_PS5_VULKAN_DIR=$KEISHO_PS5_VULKAN_DIR"
    -DSM2_BUILD_VULKAN=ON -DSM2_BUILD_OPENGL_DESKTOP=OFF -DSM2_BUILD_OPENGL_ES=OFF
    -DSM2_BUILD_SDL_RENDERER=OFF -DSM2_BUILD_TESTS=OFF
)
# The Flycast core, where the branch has it.
if [[ -d $tree/3rdparty/flycast ]]; then
    options+=(-DSM2_BUILD_FLYCAST=ON -DSM2_FLYCAST_STATIC=ON
        "-DSM2_FLYCAST_GNU_LD=${KEISHO_PS5_FLYCAST_LD:-/usr/bin/ld.bfd}")
    # The shader caches built into the title, where the branch carries them.
    seed=
    [[ -d $tree/ps5/title/flycast-seed ]] && seed=$tree/ps5/title/flycast-seed
    options+=("-DSM2_FLYCAST_SEED_DIR=$seed")
fi
say "configuring"
(cd "$tree" && $run cmake -S . -B "$build" "${options[@]}") > "$tree/build-ps5-release.cfg.log" 2>&1 ||
    { echo "configure failed: see $tree/build-ps5-release.cfg.log" >&2; exit 1; }
say "building"
# Twice: the title's link step settles on the second pass.
for pass in 1 2; do
    (cd "$tree" && $run cmake --build "$build" -j "$(nproc)") > "$tree/build-ps5-release.log" 2>&1 ||
        { echo "build failed: see $tree/build-ps5-release.log" >&2; exit 1; }
done
dist=$build/dist/PPSA99640
[[ -f $dist/eboot.bin ]] || { echo "the build left no $dist/eboot.bin" >&2; exit 1; }

# --- lay the channel out and sign it ----------------------------------------
out=$tree/build-ps5-release/channel
# A channel whose release is not a zip yet is read by builds that fetch each
# file on its own: this one release carries the files both ways, so that they
# can get to a build that reads the zip. From the next one on, only the zip.
if [[ -z ${KEISHO_RELEASE_LOOSE:-} ]]; then
    KEISHO_RELEASE_LOOSE=1
    if gh release download "$tag" -R "$repo" -p manifest-ps5.json -O - 2> /dev/null | grep -q '"archive"'; then
        KEISHO_RELEASE_LOOSE=0
    elif ! gh release view "$tag" -R "$repo" > /dev/null 2>&1; then
        KEISHO_RELEASE_LOOSE=0  # a new channel has no older build to carry over
    fi
fi
export KEISHO_RELEASE_LOOSE
"$tree/release/publish-channel.sh" "$channel" ps5 "$dist" "$out" "$notes"
if [[ ${KEISHO_RELEASE_UPLOAD:-1} != 1 ]]; then
    say "not uploaded (KEISHO_RELEASE_UPLOAD=0): the channel is in $out"
    exit 0
fi

# --- publish ----------------------------------------------------------------
manifest=manifest-ps5.json
if ! gh release view "$tag" -R "$repo" > /dev/null 2>&1; then
    say "creating the release $tag"
    prerelease=()
    [[ $channel == stable ]] || prerelease=(--prerelease)
    gh release create "$tag" -R "$repo" --target "$commit" --latest=false "${prerelease[@]}" \
        --title "PSModelX, $channel channel" \
        --notes "The rolling release the PSModelX updater reads for the $channel channel. Its files are replaced at each release; install PSModelX from a versioned release and let it update itself from here."
fi

# The archive is named by its build, and a loose file by its content, so one
# already there is the same file.
present=$(gh release view "$tag" -R "$repo" --json assets --jq '.assets[].name')
upload=()
for file in "$out"/*; do
    name=$(basename "$file")
    [[ $name == "$manifest" || $name == "$manifest.sig" ]] && continue
    grep -qxF "$name" <<< "$present" || upload+=("$file")
done
say "uploading ${#upload[@]} new file(s)"
if ((${#upload[@]} > 0)); then
    gh release upload "$tag" -R "$repo" "${upload[@]}"
fi
# The manifest and its signature go last and together: until they land, a
# console still reads the previous manifest, whose files are all still there.
gh release upload "$tag" -R "$repo" --clobber "$out/$manifest.sig" "$out/$manifest"

# The tag follows the commit that was built.
git -C "$tree" tag --force "$tag" "$commit" > /dev/null
git -C "$tree" push --quiet --force origin "refs/tags/$tag"

# Files no manifest names any more.
wanted=$( (cd "$out" && ls) )
while read -r name; do
    [[ -z $name ]] && continue
    grep -qxF "$name" <<< "$wanted" || gh release delete-asset "$tag" "$name" -R "$repo" --yes
done <<< "$present"

say "published: https://github.com/$repo/releases/tag/$tag"
