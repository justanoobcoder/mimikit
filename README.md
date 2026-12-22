# mimikit

A C++23 GUI library for native desktop apps, Wayland first. It draws with Vulkan on its own thread, and aims for correct
text input (surrounding text for input methods such as fcitx5) and light builds.

**Status: early.** The first widgets exist, but an app cannot open a window with them yet;
[the milestones](docs/design.md#milestones) say what comes when.

```sh
nix develop -c meson setup build -Dwerror=true
nix develop -c meson compile -C build
nix develop -c ./build/demo/boxes --animate
```

## Documentation

- [Architecture](docs/architecture.md): how the code works
- [Design](docs/design.md): goals, decisions and plans
- [Development](docs/development.md): building, testing, measuring
- [Known issues](docs/known-issues.md)

## License

[MIT](LICENSE)
