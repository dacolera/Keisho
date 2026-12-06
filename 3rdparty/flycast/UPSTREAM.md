# Flycast, imported as source

Copied unmodified from https://github.com/flyinghead/flycast at commit 9f4baa92a4fb9c9390e0e04f786a4a46284847aa (5 December 2026), GPL-2.0-or-later. Changes made after the import are Keisho's own and are recorded in this repository's history.

Only the bundled dependencies the libretro build needs were imported. They came from these submodule revisions:

- `core/deps/Vulkan-Headers` at b5c8f996196ba4aa6d8f97e52b5d3b6e70f7e4e2
- `core/deps/VulkanMemoryAllocator` at 1d8f600fd424278486eade7ed3e877c99f0846b1
- `core/deps/asio` at d3402006e84efb6114ff93e4f2b8508412ed80d5
- `core/deps/glslang` at fc9889c889561c5882e83819dcaffef5ed45529b
- `core/deps/libchdr` at 5f82799f2c8cad1e9cd26d39a0f8d36369a5534b
- `core/deps/libjuice` at 77daa8befd828046169adbb012d8de928bfdcdd4
- `core/deps/luabridge` at 5d21e35633a1f87ed08af115b07d3386096f792b
- `core/deps/rcheevos` at 3106e6d3d274b63c59976cb07dda94a292ab45ca
- `core/deps/tinygettext` at 41572a67f96013691685a38f0032f3c97aa34f79
- `core/deps/websocketpp` at 1b11fd301531e6df35a6107c1e8665b1e77a2d8e
- `core/deps/xbyak` at 0d67fd1530016b7c56f3cd74b3fca920f4c3e2b4
- `core/deps/tinygettext/external/tinycmmc` at 9a51e13802d930feb7261ba8876940659b258cb7

Left out of the import: the sample certificates of the asio and websocketpp examples (`*.pem`) and the prebuilt VulkanMemoryAllocator sample (`*.exe`). Nothing builds from them. The line that ignores `core/deps/glslang/` was dropped from Flycast's `.gitignore`, since that dependency is imported here.
