# Development

The toolchain only exists in the flake dev shell. The everyday commands are in [CLAUDE.md](../CLAUDE.md#commands).

Meson remembers the dev shell it was set up in: after a change to the flake's dependencies, delete `build` and set it up
again.

## Tests

| Test | Covers |
|---|---|
| `unit` | Geometry, scaling, the task queue, and `Window` with `RenderThread` on a fake platform and renderer |
| `wayland` | The Wayland backend against a small server in the test (`tests/fake_compositor.hpp`), never the running compositor |
| `vulkan_renderer` | Pixels drawn without a window, on lavapipe, with validation; any validation message fails the test |
| `includes` | Which headers each module may include |

The dev shell and the Nix package set `MIMIKIT_TEST_ICD` to lavapipe's driver file, so that the pixels are the same
everywhere. Without it the tests use the GPU.

## Sanitizers

```sh
nix develop -c meson setup build-asan -Dwerror=true -Db_sanitize=address,undefined -Db_lundef=false
nix develop -c meson setup build-tsan -Dwerror=true -Db_sanitize=thread -Db_lundef=false
```

Then `meson test -C <directory>`. Run both after touching threads, lifetimes or the Wayland or Vulkan backends.

ThreadSanitizer does not see synchronization inside libraries built without it. That is why `tests/tsan.supp` names
lavapipe, and why the code waits on condition variables instead of `std::latch`, whose last read can happen inside
libstdc++.

## The demo

`demo/boxes` shows what no test covers yet: presenting to a real window. On exit it prints the number of frames, the
peak
memory and the CPU time.

- `--animate` draws continuously. Without it the window must go idle after two frames.
- `--validate` turns on the Vulkan validation layer with synchronization checks. It must print nothing.
- `--seconds=N` quits by itself.

Resize the window, hide it on another workspace, and change the output's scale. `WAYLAND_DEBUG=client` shows every
request with its time, which is how frame pacing was measured.

To leave the desktop alone, run Umbriel headless with a runtime directory of its own:

```sh
export XDG_RUNTIME_DIR=$(mktemp -d)
unset WAYLAND_DISPLAY DISPLAY UMBRIEL_SOCKET
WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 umbriel &
WAYLAND_DISPLAY=wayland-0 ./build/demo/boxes --animate --validate --seconds=5
WAYLAND_DISPLAY=wayland-0 umbriel msg session-quit skip-confirmation
```
