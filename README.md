# ModelX

Sega arcade emulation for Linux, the PlayStation 5 and the Steam Deck.

| Edition        | Runs on                          |
|----------------|----------------------------------|
| **ModelX**     | Linux (x86_64 and aarch64)       |
| **PSModelX**   | PlayStation 5, as a native title |
| **ModelDeckX** | Steam Deck                       |

The three are built from this one source tree.

## What it runs

- **Sega Model 1, Model 2 and Model 3**, in every edition.
- **Sega Naomi, Naomi 2 and Sammy Atomiswave**, in the editions and update
  channels that carry the Flycast core (see below).

No games are included, and none are downloaded by the program. You need your
own ROM sets.

## Where it comes from

ModelX is a modified version of **Keisho**, by Daniel Martin (dmanlfc):
https://github.com/Keisho-Emu/Keisho

It started from Keisho 0.9, and Keisho is its engine: the Model 1, 2 and 3
emulation, the renderers, the frontend and nearly everything else here are
Keisho's work. This fork adds the PS5 and Steam Deck editions, the network
layer and the self-update of the PS5 title, and the integration of the
Flycast core. It is not Keisho and is not endorsed by its author; problems
with it belong here, not there.

Naomi, Naomi 2 and Atomiswave run on **Flycast**, by flyinghead and its
contributors: https://github.com/flyinghead/flycast

Flycast is not only the inspiration for that support: its code is built into
the editions that have it (`3rdparty/flycast`), under its own licence.

Keisho itself stands on the reverse engineering of the MAME project and on
code from Supermodel. `NOTICE` has the full credits, component by component.

## Updates on the PS5

PSModelX updates itself from one of three channels, chosen in
System > Updates:

- **stable**: only what was proven on experimental;
- **experimental**: features picked one by one after testing on dev;
- **dev**: everything.

`release/README.md` describes the channels and how a release is made.

## Building

The Linux edition builds with CMake 3.24 or later and a C++20 compiler:

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build -j

The PS5 title needs the PS5 payload SDK and a Vulkan driver for the console;
`release/release-ps5.sh` lists what it takes.

## Licence

GNU General Public License, version 3 or later, with the additional terms
Keisho carries under section 7 of that licence. See `LICENSE` and `NOTICE`.
The code derived from MAME keeps its BSD 3-Clause licence, the code from
Supermodel its GPL, and Flycast its own GPL (version 2 or later).
