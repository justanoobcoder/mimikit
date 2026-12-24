# Building

## Dependencies

To run an app: Linux, a Wayland compositor, the Vulkan loader, and a driver for Vulkan 1.3 or OpenGL ES 3.0.

To build:

- GCC 15 or newer. Other compilers are not tested.
- Meson 1.3 or newer, Ninja, pkg-config, `glslang`, `wayland-scanner` and Python 3
- These libraries, with their development files:

| For | Libraries |
|---|---|
| Window system | wayland, wayland-protocols, libxkbcommon |
| Rendering | Vulkan headers and loader, libglvnd (`egl` and `glesv2`), wayland-egl, which is part of wayland, [VulkanMemoryAllocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) |
| Text | fontconfig, freetype, harfbuzz, fribidi, libunibreak |
| Images | libpng, libjpeg-turbo (`libturbojpeg`), libwebp, [lunasvg](https://github.com/sammycage/lunasvg) |
| D-Bus | libsystemd |
| Tests, which are always built | [doctest](https://github.com/doctest/doctest), `harfbuzz-subset`, which comes with harfbuzz |

To run the tests, the `wayland` one also needs `dbus-daemon`, which it starts for itself.

Older versions than these are known to fail, or are not tested: libjpeg-turbo 3, wayland-protocols 1.49, Vulkan headers
1.4.341, fontconfig 2.17.

On Fedora:

```sh
sudo dnf install gcc-c++ meson pkgconf-pkg-config glslang python3 wayland-devel wayland-protocols-devel \
  libxkbcommon-devel vulkan-headers vulkan-loader-devel VulkanMemoryAllocator-devel libglvnd-devel fontconfig-devel \
  freetype-devel harfbuzz-devel fribidi-devel libunibreak-devel libpng-devel turbojpeg-devel libwebp-devel \
  lunasvg-devel systemd-devel doctest-devel dbus-daemon
```

On Arch Linux, `lunasvg`, `plutovg` (which it needs) and `vulkan-memory-allocator` come from the AUR, the rest from the
repositories:

```sh
sudo pacman -S --needed base-devel meson glslang python wayland wayland-protocols libxkbcommon vulkan-headers \
  vulkan-icd-loader libglvnd fontconfig freetype2 harfbuzz fribidi libunibreak libpng libjpeg-turbo libwebp \
  systemd-libs doctest dbus
```

The AUR's `lunasvg` 3.5.0-2 is a static library that cannot be linked into mimikit. Clone the package, add
`-DBUILD_SHARED_LIBS=ON` to the `cmake -B build` line of its `PKGBUILD`, and install it with `makepkg -si`.

On Debian testing and Ubuntu 26.10:

```sh
sudo apt install g++ cmake curl meson pkg-config glslang-tools python3 libwayland-dev wayland-protocols \
  libxkbcommon-dev libvulkan-dev libvulkan-memory-allocator-dev libegl-dev libgles-dev libfontconfig-dev \
  libfreetype-dev libharfbuzz-dev libfribidi-dev libunibreak-dev libpng-dev libturbojpeg0-dev libwebp-dev \
  libsystemd-dev doctest-dev dbus-daemon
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

## Build and install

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

The tests also need fixed fonts and software drivers for Vulkan and OpenGL, which the dev shell sets up. See
[Development](development.md).
