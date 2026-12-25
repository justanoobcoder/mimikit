> [!WARNING]
> **AI slop ahead.** Most of this code is written by AI. This is a personal project, made for my own use: expect bugs and
> breaking changes. Use it at your own risk.

# mimikit

A C++23 GUI library for native desktop apps, Wayland first. It draws with OpenGL or Vulkan on its own thread, and aims
for correct text input (surrounding text for input methods such as fcitx5) and light builds.

The basics for utility apps are there: text fields, buttons, lists, images, dialogs, menus, light and dark, and
background work. See [what is missing](docs/known-issues.md#missing-features). The API is not stable yet.

## Building

With the [dependencies](docs/building.md#dependencies) installed, or in the shell of `nix develop`:

```sh
meson setup build --buildtype=release
meson compile -C build
./build/demo/hello
```

[Building](docs/building.md) has the packages for Fedora, Arch Linux, Debian and Ubuntu.

## Documentation

- [Usage](docs/usage.md): writing an app
- [Testing an app](docs/testing-apps.md): clicking and typing in the windows of an app, in its tests
- [API reference](docs/development.md#api-reference): every widget and its options, made from the headers
- [Architecture](docs/architecture.md): how the code works
- [Design](docs/design.md): goals, decisions and their reasons, budgets
- [Building](docs/building.md): dependencies, packages per distribution, installing
- [Development](docs/development.md): testing, sanitizers, demos
- [Known issues](docs/known-issues.md): missing features and limits
- [Changelog](CHANGELOG.md): what changed in each version

## License

[MIT](LICENSE)
