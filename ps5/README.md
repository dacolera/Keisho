# Keisho on a jailbroken PS5

Keisho runs on a jailbroken PS5 as a **native title**: a `PPSA99640` folder
that ShadowMountPlus installs with an icon on the home screen, drawing through
the console's GPU with Vulkan on RADV. It was brought up on a PS5 Pro on
firmware 13.60, where Model 1 and Model 2 sets play with sound, the
DualSense, save states, render scale and 16:9.

Nothing here is official Sony software, and nothing in it comes from a
console: the GPU driver, the title runtime and the signing tool are the
community's open source projects listed below.

## What is in this folder

| Path | What it is |
| --- | --- |
| `sdl3/` | PS5 drivers for SDL3 (video-out framebuffer and Vulkan on `VK_KHR_display`, audio-out, scePad, filesystem), adapted from the ps5-payload-dev SDL2 port, and `SDL3PS5.cmake`, which builds a copy of the vendored SDL with them. `3rdparty/SDL` stays upstream's. |
| `pkg/` | `make-pkg.sh`, which turns the title folder into a self-contained fake package (fPKG) with PS5 UltraPack's pkg tool (see below). |
| `title/` | `link-title.sh`, the link rule of a title build: RADV, the title CRT, the platform layer's libc replacements, signing, and the title folder; `sce_sys/` holds `param.json` and the icon. |
| `vulkan/volk/` | volk (MIT): a title has no Vulkan loader, so every command goes through it. |

The console side of the code is `src/osd/ps5_platform.*` (paths under
`/data/keisho`, `/app0`, the title's exit through the shell) and `__PROSPERO__`
blocks elsewhere.

## Builds

**The native title** (what to install), with Vulkan:

```sh
cmake -S . -B build-ps5-title -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=<PS5_VulkanTemplate>/.deps/native/ps5-payload-sdk/toolchain/prospero.cmake \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_SCAN_FOR_MODULES=OFF \
    -DSM2_PS5_TITLE=ON -DSM2_BUILD_VULKAN=ON -DSM2_BUILD_OPENGL_DESKTOP=OFF \
    -DSM2_BUILD_TESTS=OFF \
    -DSM2_PS5_VULKAN_DIR=<PS5_Vulkan> \
    -DSM2_PS5_RADV_DIR=<PS5_Vulkan>/.deps/native/radv-release
cmake --build build-ps5-title      # -> build-ps5-title/dist/PPSA99640/
```

It needs, built beside each other as mihawk-99/PS5_VulkanTemplate's
`ps5/tools/bootstrap.sh` lays them out: [PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan)
(its RADV release, built from [PS5_Mesa](https://github.com/mihawk-99/PS5_Mesa)
with `tools/build-radv.sh release`; its native tool and `runtime/libc.prx`, from
`make`), and the payload SDK fork the template pins (`ps5/tools/setup-sdk.sh`),
whose toolchain file is used above. Clang 18 links them; `link-title.sh`
handles what LLD 18 does differently from the newer LLD those projects use.

**A homebrew** for the websrv homebrew loader, with no GPU access: the
software renderer through the SDL_Renderer presenter, built with the plain
ps5-payload-dev SDK v0.50 toolchain, `-DSM2_BUILD_OPENGL_DESKTOP=OFF
-DSM2_BUILD_VULKAN=OFF -DSM2_BUILD_SDL_RENDERER=ON`. Its `bin/keisho` goes to
`/data/homebrew/Keisho/eboot.elf`, with `games.xml` and `lang/` beside it.

**The core benchmark**, `-DSM2_CORE_ONLY=ON` with the same SDK, builds
`keisho-bench`: the emulated machine and the software renderer timed headless,
to see whether a new target holds full speed before anything else is ported.

## Installing the title

1. Copy `dist/PPSA99640/` to `/data/homebrew/PPSA99640/` on the console (FTP).
2. Run ShadowMountPlus (1.7beta4 or later). It registers the folder, the
   **Keisho** icon appears on the home screen, and it gives the title `/data`.
3. ROMs can stay on a USB drive (the first one, `/mnt/usb0`) or go in
   `/data/keisho/roms/`: "Find my ROMs" (Square on the system wheel, or
   Settings > Paths) searches both and sets each system's folder. Settings,
   saves and `keisho.log` are in `/data/keisho/`.

## Model 3 and the JIT (root)

Model 1 and Model 2 run interpreted. Model 3 (PowerPC) needs the recompiling
JIT, and the JIT needs executable memory, which on the PS5 means the process
must be **root** (uid 0): `sceKernelJitCreateSharedMemory` fails without it.
The signature authid is not enough; a cold boot with only kstuff and the
Prospero manager in the autoload stays unprivileged, and Model 3 falls back to
the interpreter (slow, but it still runs, with no crash).

At startup the title asks the jailbreak for root by writing the request
markers the resident helpers watch: `/download0/elevate_proc` (Lapy) and
`/download0/etahen_jailbreak` (etaHEN, OnionHEN, the PS5SX2 Helper), then the
command ports 9028 and 9069 last. One of these daemons has to be resident and
watching, so the console needs it running before the title starts. Confirm in
`/data/keisho/keisho.log`: `ps5: uid after elevation attempts: 0` means root,
and the `no JIT authid` note is gone.

**Tip: elevate on a cold boot, no PS5SX2.** The simplest resident answerer is
the **PS5SX2 Helper** (`PS5SXHelper.elf`, based on OnionHEN), which ships in
the PS5SX2 release and sits next to its `eboot.bin` on the console. Put that
ELF in your payload autoload, beside kstuff and the Prospero manager, and it
loads at boot; the title is then elevated the first time it opens, with no need
to launch PS5SX2 first. Without it, open PS5SX2 once per boot: its helper stays
resident and elevates the title afterwards. The title id `PPSA99640` must be in
the helper's `/data/whitelist.txt`.

## Packaging as a self-contained fPKG

The title can instead be built as one `.pkg` that kstuff installs and that
runs **on its own**, with no ShadowMountPlus. It is a different title id,
`PPSA99641`, and self-contained: a packaged title is confined to its sandbox,
with no `/data` and no USB, so the ROMs are packed inside it and it keeps its
config and saves in `/download0`, which the system gives every app.

```sh
# Put the ROMs to bundle in the title folder first (your own sets; none ship):
cp *.zip build-ps5-title/dist/PPSA99640/roms/
ps5/pkg/make-pkg.sh build-ps5-title/dist/PPSA99640 build-ps5-title/pkg
# -> build-ps5-title/pkg/UP9000-PPSA99641_00-KEISHOEMULATOR00-A0100-V0100.pkg
```

`make-pkg.sh` packs the whole folder (the signed `eboot.bin`, `sce_module`,
`sce_sys`, `games.xml`, `lang`, `systems`, and `roms/` when present) with the
`ffpfsc-pkg-tool` of [PS5 UltraPack](https://github.com/knutwurst/ps5-ultrapack)
(GPL-3.0), which carries drakmor's LibProsperoPkg 1.2.0 and the fixes a retail
console needs to mount and launch it (an icon DDS in the package, the right DRM
type). An earlier build from LibProsperoPkg alone installed but failed to
launch with CE-100096-6. It runs in the official .NET 10 SDK container; build
the tool once from the ps5-ultrapack checkout and point `PKG_TOOL` at it, or
let `make-pkg.sh` find it at `~/Applications/ps5-dev/ps5-ultrapack/out/`. Run
it where Docker is, not inside the toolchain container.

When `roms/` is packed, the console build knows the ROMs are bundled: the ROM
folder is fixed at `/app0/roms` (no browsing, no "Find my ROMs"), and the
picture is locked at full render scale and 16:9, the fixed hardware's best.
To change the games, rebuild the package with a different ROM set.

Install it with the package installer kstuff provides; needs kstuff with PS5
fake-package support (Kstuff-NG, or a 13.60 build that mounts `PPSA` packages).
The `PPSA99641` package and the `PPSA99640` ShadowMountPlus folder are different
title ids, so both can be installed at once without clashing.

## Controls

The PS and Create buttons belong to the system, so the touchpad click stands
in for them: its **left half is Back** (coin) and its **right half is Guide**.
Guide's shortcuts then work as everywhere: right half + Cross opens the
settings, + Options goes back to the game list or quits, + Square and
+ Triangle quick-save and quick-load. Options is Start.

## Credits

- [mihawk-99](https://github.com/mihawk-99): PS5_Vulkan (RADV for the PS5),
  PS5_Mesa, the payload SDK fork and its platform layer, PS5_VulkanTemplate.
- [ps5-payload-dev](https://github.com/ps5-payload-dev) (John Törnblom): the
  payload SDK, its SDL2 port the SDL3 drivers start from, elfldr, websrv,
  ftpsrv, klogsrv.
- BlackBearReloaded: the title runtime (`libc.prx`) and the native app
  boilerplate PS5_Vulkan builds on.
- drakmor: ShadowMountPlus.
