> [!WARNING]
> **AI slop ahead.** Most of this code is written by AI. This is a personal project, made for my own use: expect bugs and
> breaking changes. Use it at your own risk.

# mimikit

A C++23 GUI library for native desktop apps, Wayland first. It draws with Vulkan on its own thread, and aims for correct
text input (surrounding text for input methods such as fcitx5) and light builds.

The basics for utility apps are there: text fields, buttons, lists, images, dialogs, menus, light and dark, and
background work. See [what is missing](docs/known-issues.md#missing-features). The API is not stable yet.

## Dependencies

To run an app: Linux, a Wayland compositor and a Vulkan 1.3 driver.

To build:

- GCC 15 or newer. Other compilers are not tested.
- Meson 1.3 or newer, Ninja, pkg-config, `glslang`, `wayland-scanner` and Python 3
- These libraries, with their development files:

| For | Libraries |
|---|---|
| Window system | wayland, wayland-protocols, libxkbcommon |
| Rendering | Vulkan headers and loader, [VulkanMemoryAllocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) |
| Text | fontconfig, freetype, harfbuzz, fribidi, libunibreak |
| Images | libpng, libjpeg-turbo (`libturbojpeg`), libwebp, [lunasvg](https://github.com/sammycage/lunasvg) |
| D-Bus | libsystemd |
| Tests, which are always built | [doctest](https://github.com/doctest/doctest) |

Older versions than these are known to fail, or are not tested: libjpeg-turbo 3, wayland-protocols 1.49, Vulkan headers
1.4.341, fontconfig 2.17.

On Fedora:

```sh
sudo dnf install gcc-c++ meson pkgconf-pkg-config glslang python3 wayland-devel wayland-protocols-devel \
  libxkbcommon-devel vulkan-headers vulkan-loader-devel VulkanMemoryAllocator-devel fontconfig-devel freetype-devel \
  harfbuzz-devel fribidi-devel libunibreak-devel libpng-devel turbojpeg-devel libwebp-devel lunasvg-devel \
  systemd-devel doctest-devel
```

On Arch Linux, `lunasvg`, `plutovg` (which it needs) and `vulkan-memory-allocator` come from the AUR, the rest from the
repositories:

```sh
sudo pacman -S --needed base-devel meson glslang python wayland wayland-protocols libxkbcommon vulkan-headers \
  vulkan-icd-loader fontconfig freetype2 harfbuzz fribidi libunibreak libpng libjpeg-turbo libwebp systemd-libs doctest
```

The AUR's `lunasvg` 3.5.0-2 is a static library that cannot be linked into mimikit. Clone the package, add
`-DBUILD_SHARED_LIBS=ON` to the `cmake -B build` line of its `PKGBUILD`, and install it with `makepkg -si`.

On Debian testing and Ubuntu 26.10:

```sh
sudo apt install g++ cmake curl meson pkg-config glslang-tools python3 libwayland-dev wayland-protocols \
  libxkbcommon-dev libvulkan-dev libvulkan-memory-allocator-dev libfontconfig-dev libfreetype-dev libharfbuzz-dev \
  libfribidi-dev libunibreak-dev libpng-dev libturbojpeg0-dev libwebp-dev libsystemd-dev doctest-dev
```

They have no package of `lunasvg`, so build it from source. This installs it to `/usr/local`:

```sh
curl -L https://github.com/sammycage/lunasvg/archive/refs/tags/v3.5.0.tar.gz | tar xz
cmake -S lunasvg-3.5.0 -B lunasvg-build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build lunasvg-build
sudo cmake --install lunasvg-build && sudo ldconfig
```

Debian 13 and Ubuntu 26.04 LTS are too old: their libjpeg-turbo and wayland-protocols, and on Debian 13 also GCC,
fontconfig and the Vulkan headers. Use Nix there.

## Building

```sh
meson setup build --buildtype=release
meson compile -C build
./build/demo/hello
sudo meson install -C build    # optional: the library, the headers and a pkg-config file
```

With Nix, the flake's dev shell has all dependencies, so nothing needs to be installed:

```sh
nix develop -c meson setup build
nix develop -c meson compile -C build
nix develop -c ./build/demo/hello
```

The tests also need fixed fonts and a software Vulkan driver, which the dev shell sets up. See
[Development](docs/development.md).

## Documentation

- [Usage](docs/usage.md): writing an app
- [API reference](docs/development.md#api-reference): every widget and its options, made from the headers
- [Architecture](docs/architecture.md): how the code works
- [Design](docs/design.md): goals, decisions and their reasons, budgets
- [Development](docs/development.md): building, testing, demos
- [Known issues](docs/known-issues.md): missing features and limits

## License

[MIT](LICENSE)
