#!/usr/bin/env bash
# Keisho as a PS5 native title: link against RADV, sign, and lay out the title
# folder that ShadowMountPlus installs with an icon.
#
# Used as CMake's link rule for the keisho target when SM2_PS5_TITLE is on:
#   link-title.sh <output> <object or library or -l flag>...
# with PS5_VULKAN_DIR, PS5_PAYLOAD_SDK, RADV_ARCHIVE, KEISHO_TITLE_DIR (the
# folder to fill: dist/<TITLE_ID>) and KEISHO_SOURCE_DIR in the environment.
#
# Adapted from mihawk-99/PS5_VulkanTemplate's ps5/tools/link-title.sh (MIT):
# the link is PS5_Vulkan's recipe (tools/radv-link.sh), its title CRT, its
# native tool (ELF -> the console's fake SELF) and its generated libc.prx.
set -euo pipefail

out=$1
shift
vulkan=${PS5_VULKAN_DIR:?}
sdk=${PS5_PAYLOAD_SDK:?}
archive=${RADV_ARCHIVE:?}
title_dir=${KEISHO_TITLE_DIR:?}
source_dir=${KEISHO_SOURCE_DIR:?}
work="$(dirname "$out")/title-link"
tool="$vulkan/build/host/ps5-native-tool"
native="$vulkan/tooling/native"
export PS5_CLANG=${PS5_CLANG:-$(command -v clang || true)}

for file in "$archive" "$tool" "$sdk/bin/prospero-lld" "$vulkan/tools/radv-link.sh" "$vulkan/runtime/libc.prx"; do
    [[ -e $file ]] || { echo "link-title.sh: missing $file" >&2; exit 2; }
done
mkdir -p "$work/obj" "$work/stubs"

# CMake hands over the compiler's link line: keep the inputs the linker reads,
# translate -Wl, options and drop the compiler-only flags.
inputs=()
for argument in "$@"; do
    case $argument in
        -Wl,*) IFS=',' read -r -a parts <<< "${argument#-Wl,}"; inputs+=("${parts[@]}") ;;
        -l* | -L* | *.a | *.o | *.so) inputs+=("$argument") ;;
        -pthread | -fPIC | -fpic | -pie | -O* | -g* | -m* | -f* | --target=* | --sysroot=* | -rdynamic) ;;
        *) inputs+=("$argument") ;;
    esac
done

cc() { PS5_PAYLOAD_SDK="$sdk" sh "$vulkan/tooling/prospero-clang18" "$@"; }

# The title's CRT: calls main, then catchReturnFromMain (osd/ps5_platform.cpp).
cc -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$native/app_crt.cpp" -o "$work/obj/app_crt.o"
# RADV calls AGC, which the SDK has no stubs for: these name its imports.
stub() {
    cc -std=c11 -O2 -fPIC -c "$vulkan/$2" -o "$work/obj/${1}_stub.o"
    "$sdk/bin/prospero-lld" --shared -soname "${1}.prx" -o "$work/stubs/${1}.so" "$work/obj/${1}_stub.o"
}
stub libSceAgc vendor/ps5/sdk/stubs/agc_canary_link_stub.c
stub libSceAgcDriver vendor/ps5/sdk/stubs/agc_driver_canary_link_stub.c

# shellcheck source=/dev/null
source "$vulkan/tools/radv-link.sh"
radv_link_recipe "$vulkan" "$sdk" "$archive" || exit 2

title_link() {
    "$sdk/bin/prospero-lld" "$@" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" \
        --version-script "$native/app-symbols.map" --exclude-libs=ALL \
        -e _start -o "$work/llvm-pie.elf" \
        "$work/obj/app_crt.o" "${inputs[@]}" \
        "$work/stubs/libSceAgc.so" "$work/stubs/libSceAgcDriver.so" \
        "${radv_link_inputs[@]}" \
        --as-needed "$sdk"/target/lib/*.so
}

# LLD 18 keeps undefined weak references dynamic in a PIE, and the native tool
# then wants an import for each: RADV's dispatch tables name every entry point
# weakly, including the ones it does not define. Link, then link again with
# those that no system module exports defined as 0, which is what an unresolved
# weak reference is.
title_link

# The platform layer (libps5platform, ps5platform/libc.h) carries ps5_<name>
# for each libc function a title lacks, is refused or faults in (getcwd,
# realpath, opendir, sysconf, localtime_r...). PS5_Vulkan's recipe binds the
# ones RADV uses; bind every other one this title imports, kept local so the
# converter sees no export.
platform_internal='^(heap_|fdv_|ftp_|offload_|platform_|exec_|shm_|vrange_|klog_|elevation_|musl_|join_path$|memory_query$|thread_stacks$|fp_ieee$)'
imported=$("$sdk/bin/llvm-nm" -D --undefined-only "$work/llvm-pie.elf" 2>/dev/null |
    awk '{ sub(/@.*/, "", $2); print $2 }' | sort -u)
already=" ${radv_link_flags[*]} "
# A name whose ps5_<name> calls <name> itself stays unbound, or it would call
# itself: ps5_sysconf answers the CPU count and hands the rest to sysconf,
# ps5_pthread_exit ends in pthread_exit. Judged per archive member: the
# member defining ps5_<name> and also referencing <name>.
platform_members=$("$sdk/bin/llvm-nm" -A "$sdk/target/lib/libps5platform.a" 2>/dev/null)
platform_calls=$(awk '
    { sym = $NF; type = $(NF-1); member = $1 }
    type == "T" && sym ~ /^ps5_/ { defines[member, substr(sym, 5)] = 1 }
    type == "U" { uses[member, sym] = 1 }
    END { for (key in uses) if (key in defines) { split(key, k, SUBSEP); print k[2] } }
' <<< "$platform_members" | sort -u)
platform_bind=()
: > "$work/platform-local.map.names"
while read -r name; do
    [[ -n $name ]] || continue
    [[ $already == *" --defsym=$name=ps5_$name "* ]] && continue
    grep -qx -- "$name" <<< "$platform_calls" && continue
    platform_bind+=("--defsym=$name=ps5_$name")
    echo "        $name;" >> "$work/platform-local.map.names"
done < <(comm -12 \
             <("$sdk/bin/llvm-nm" --defined-only "$sdk/target/lib/libps5platform.a" 2>/dev/null |
                   awk '$2 == "T" && $3 ~ /^ps5_/ { sub(/^ps5_/, "", $3); print $3 }' |
                   grep -Ev "$platform_internal" | sort -u) \
             <(printf '%s\n' "$imported"))
if (( ${#platform_bind[@]} )); then
    { printf '{\n    local:\n'; cat "$work/platform-local.map.names"; printf '};\n'; } > "$work/platform-local.map"
    platform_bind+=(--version-script "$work/platform-local.map")
    echo "link-title.sh: ${#platform_bind[@]} libc name(s) bound to the platform layer: $(tr -d ' ;\n' < "$work/platform-local.map.names" | head -c 0)$(sed 's/[ ;]//g' "$work/platform-local.map.names" | tr '\n' ' ')" >&2
    title_link "${platform_bind[@]}"
fi

exported=$(for library in "$sdk"/target/lib/*.so "$work/stubs/libSceAgc.so" "$work/stubs/libSceAgcDriver.so"; do
    "$sdk/bin/llvm-nm" -D --defined-only "$library" 2>/dev/null | awk '{ print $NF }'
done | sort -u)
weak_zero=()
while read -r name; do
    [[ -n $name ]] && weak_zero+=("--defsym=$name=0")
done < <(comm -23 \
             <("$sdk/bin/llvm-nm" -D --undefined-only "$work/llvm-pie.elf" 2>/dev/null |
                   awk '$1 == "w" { sub(/@.*/, "", $2); print $2 }' | sort -u) \
             <(printf '%s\n' "$exported"))
if (( ${#weak_zero[@]} )); then
    echo "link-title.sh: ${#weak_zero[@]} undefined weak symbol(s) bound to 0" >&2
    title_link "${platform_bind[@]}" "${weak_zero[@]}"
fi

# An import that only libkernel_sys or libScePosixForWebKit define links, then
# jumps to address 0 at run time: refuse it here (as the template does).
null_imports=$(comm -23 \
    <("$sdk/bin/llvm-nm" -D --undefined-only "$work/llvm-pie.elf" |
        awk '$1 == "U" { sub(/@.*/, "", $2); print $2 }' | sort -u) \
    <(for library in "$sdk"/target/lib/*.so "$work/stubs/libSceAgc.so" "$work/stubs/libSceAgcDriver.so"; do
        case ${library##*/} in libkernel_sys.so | libScePosixForWebKit.so) continue ;; esac
        "$sdk/bin/llvm-nm" -D --defined-only "$library" 2>/dev/null | awk '{ print $NF }'
    done | sort -u))
if [[ -n $null_imports ]]; then
    echo "link-title.sh: imports no title module exports (null at run time): ${null_imports//$'\n'/ }" >&2
    exit 1
fi

"$tool" link --in "$work/llvm-pie.elf" --out "$work/eboot.elf" \
    --stub-dir "$sdk/target/lib" --stub "$work/stubs/libSceAgc.so" \
    --stub "$work/stubs/libSceAgcDriver.so" --module-sdk 0x02000009 \
    --companion-sdk 0x08050001 --file-name eboot.elf > /dev/null

# The title folder.
mkdir -p "$title_dir/sce_sys" "$title_dir/sce_module"
"$tool" self --sign --in "$work/eboot.elf" --out "$title_dir/eboot.bin" --magic 0x1D3D154F > /dev/null
"$tool" self --inspect --file "$title_dir/eboot.bin" > /dev/null
cp "$source_dir/ps5/title/sce_sys/param.json" "$title_dir/sce_sys/param.json"
cp "$source_dir/ps5/title/sce_sys/icon0.png" "$title_dir/sce_sys/icon0.png"
cp "$vulkan/runtime/libc.prx" "$title_dir/sce_module/libc.prx"
cp "$source_dir/data/games.xml" "$title_dir/games.xml"
rm -rf "$title_dir/lang" && mkdir -p "$title_dir/lang"
cp "$source_dir"/data/lang/*.po "$title_dir/lang/" 2>/dev/null || true
cp "$source_dir"/data/lang/*.ttf "$source_dir"/data/lang/OFL.txt "$title_dir/lang/" 2>/dev/null || true
# The system wheel's backdrops and badges (data/systems/model1.jpg, model1_logo.png ...),
# when there are any.
rm -rf "$title_dir/systems" && mkdir -p "$title_dir/systems"
cp "$source_dir"/data/systems/*.jpg "$source_dir"/data/systems/*.png "$title_dir/systems/" 2>/dev/null || true
# The boot splash lockup (data/branding/boot_logo.png): our own brand asset, so
# it ships in the title (unlike the third-party covers and backdrops).
rm -rf "$title_dir/branding" && mkdir -p "$title_dir/branding"
cp "$source_dir"/data/branding/* "$title_dir/branding/" 2>/dev/null || true
# The ELF CMake expects at <output>, for its own bookkeeping.
cp "$work/llvm-pie.elf" "$out"
echo "==> $(basename "$title_dir"): eboot.bin $(stat -c %s "$title_dir/eboot.bin") bytes in $title_dir" >&2
