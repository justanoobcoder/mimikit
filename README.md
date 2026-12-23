# mimikit

A C++23 GUI library for native desktop apps, Wayland first. It draws with Vulkan on its own thread, and aims for correct
text input (surrounding text for input methods such as fcitx5) and light builds.

**Status: early.** An app can open windows with text, buttons, text fields, checkboxes,
switches, selects, long lists, dialogs, context menus and layout, light or dark, and run work in the background;
[the missing features](docs/design.md#missing-features) are listed in the design.

```sh
nix develop -c meson setup build -Dwerror=true
nix develop -c meson compile -C build
nix develop -c ./build/demo/hello
```

## Documentation

- [Usage](docs/usage.md): writing an app
- [API reference](docs/development.md#api-reference): every widget and its options, made from the headers
- [Architecture](docs/architecture.md): how the code works
- [Design](docs/design.md): goals, decisions and missing features
- [Development](docs/development.md): building, testing, measuring
- [Known issues](docs/known-issues.md)

## License

[MIT](LICENSE)
