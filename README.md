> [!WARNING]
> **AI slop ahead.** Most of this code is written by AI. This is a personal project, made for my own use: expect bugs and
> breaking changes. Use it at your own risk.

# mimikit

A C++23 GUI library for native desktop apps, Wayland first. It draws with Vulkan on its own thread, and aims for correct
text input (surrounding text for input methods such as fcitx5) and light builds.

The basics for utility apps are there: text fields, buttons, lists, images, dialogs, menus, light and dark, and
background work. See [what is missing](docs/known-issues.md#missing-features). The API is not stable yet.

```sh
nix develop -c meson setup build -Dwerror=true
nix develop -c meson compile -C build
nix develop -c ./build/demo/hello
```

## Documentation

- [Usage](docs/usage.md): writing an app
- [API reference](docs/development.md#api-reference): every widget and its options, made from the headers
- [Architecture](docs/architecture.md): how the code works
- [Design](docs/design.md): goals, decisions and their reasons, budgets
- [Development](docs/development.md): building, testing, demos
- [Known issues](docs/known-issues.md): missing features and limits

## License

[MIT](LICENSE)
