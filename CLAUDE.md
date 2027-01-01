# CLAUDE.md

mimikit is a C++23 GUI library for native desktop apps, written from scratch. Linux on Wayland comes first; other
platforms must stay possible, but no code is written for them yet. The first target is utility apps: forms, lists,
settings, dialogs.

Docs, each the source of truth for its topic. Read the relevant one before a change:

- `docs/usage.md`: writing an app
- `docs/testing-apps.md`: testing the windows of an app
- `docs/architecture.md`: how the code works: modules, threads, the life of a frame, widgets, text, rendering
- `docs/design.md`: goals, decisions with their reasons, layers, input-method rules, budgets
- `docs/building.md`: dependencies, and building without Nix
- `docs/development.md`: the dev shell, testing, sanitizers, trying things in a private compositor, CI, releasing
- `docs/known-issues.md`: missing features, and limits that users notice

## Commands

The toolchain only exists in the flake dev shell:

```sh
nix develop -c meson setup build -Dwerror=true      # once
nix develop -c meson compile -C build
nix develop -c meson test -C build
nix develop -c ninja -C build clang-format          # clang-format-check only reports
nix develop -c ninja -C build clang-tidy
nix develop -c ninja -C build api-docs              # the API reference, after a change to a public header
nix fmt flake.nix nix/package.nix
nix develop -c ./build/demo/boxes --animate --validate   # a window, on the running compositor
```

## Priorities

When two goals conflict, the earlier one wins:

1. Correct text input. Vietnamese through fcitx5 with surrounding text must work, at any scale.
2. A responsive UI thread: it never waits for the GPU, the compositor or I/O.
3. Light builds. This is why the library is C++ and not Rust; budgets are in `docs/design.md`.
4. Portability.

## Workflow

- **One commit per small task**, as soon as its checks pass (format, lint, tests). Conventional Commits in English,
  scope = module: `feat(wayland): ...`, `fix(text): ...`, `perf(renderer): ...`. No unrelated changes in a commit.
- **Docs are part of the task, in the same commit as the code**: how it works in `docs/architecture.md`, decisions in
  `docs/design.md`, missing features and gaps in `docs/known-issues.md`, working rules in this file. Public headers
  document every type and function for app authors. When a topic has enough real content, give it its own file without
  asking, for example `docs/usage.md` for app authors, and link it from `README.md`. Each fact lives in one file; the
  others link to it. A task whose docs are missing or outdated is not done; say so in prompts to subagents too.
- **Demos are part of the task too.** After adding or changing a widget, check the demos that use it and update them to
  the change. If no demo shows the new widget or feature, extend a fitting one or add a new one, with its rows in the
  tables of `docs/development.md`. Say so in prompts to subagents too.
- **A change that app authors notice gets a line in `CHANGELOG.md`**, in the same commit; see "Changelog" below. Say so
  in prompts to subagents too.
- **Docs are for people to read**: short, the big picture and the rules that are easy to break. Details of one function
  or class go in a comment beside the code. Check every statement against the code.
- **Every change to code gets a review**, however small, before it is reported as done. Only a change to nothing but docs
  needs none. Tasks that belong together, such as a feature branch, are reviewed together at the end:
  1. Run clang-format, clang-tidy, the build and the tests. All must be clean before a review starts.
  2. Run the `cpp-reviewer` agent (`.claude/agents/cpp-reviewer.md`) on the change. Its file lists what it looks for.
  3. Fix every finding, in small commits like any other task. Ask the user about those that need their decision, and
     fix the others meanwhile.
  4. Repeat from step 1 with the same reviewer: are the findings fixed, and did the fixes add new ones? Stop when
     nothing is left, or only a few nits. The number of rounds has no limit, but if a finding comes back after two
     attempts to fix it, ask the user instead of trying again.
  5. Record what is left in `docs/known-issues.md` with the reason.
  6. Report to the user: what was fixed and what is left.
- **No `nix build`** in this workflow: it rebuilds everything each time, and a library has no package to install. Build
  and test with meson. Both this and the review rounds override other instructions that say otherwise.
- For a change that should make something faster or smaller, measure before and after, and drop it if the gain does not
  show.

## Changelog

`CHANGELOG.md` is for app authors, and a release takes its notes from it. Add to `## Unreleased`, never to a version
that is released. The sections, in this order, without the empty ones:

| Section | For |
|---|---|
| `### Breaking` | What can break an app that worked: an API that was removed or renamed, or behaves differently |
| `### Added` | New APIs and features |
| `### Fixed` | Bugs that an app or its users could notice |
| `### Improved` | What got faster, smaller or better |

- One short line for each change: what changed, not how it works or why. Name the API in backticks.
- Each change is listed once, under Breaking if it is one. For a rename or removal, name what to use instead.
- Leave out what app authors do not notice: refactoring, tests, CI, docs, and bugs that were never released.
- When a later commit changes something unreleased, edit its line instead of adding one.

```markdown
### Breaking

- Removed `Foo`, use `Bar`

### Fixed

- `TextField` lost the selection after a paste
```

## Architecture rules

- Public headers (`include/mimikit/`) include only the standard library and each other. Never Wayland, Vulkan,
  OpenGL or FreeType.
- Platform headers stay in `src/platform/<name>/`, Vulkan and OpenGL headers in their renderer. `ui`, `text`, `reactive`
  and `scene` do not know which platform or renderer runs.
- Widgets and signals belong to the UI thread and have no locks. Other threads use `App::Post`.
- Only the render thread commits a `wl_surface` that has a swapchain, because `vkQueuePresentKHR` and `eglSwapBuffers`
  commit it. Surface state (`ack_configure`, geometry, viewport) travels with the frame it belongs to.
- Vulkan objects are owned by RAII wrappers, but a destructor must not destroy an object the GPU may still use. It hands
  the handle to the render thread's deletion queue, which destroys it once the last frame that used it has finished.
- The Vulkan and the OpenGL renderer draw the same pixels: change both, and their shaders, together.
- Nothing dirty, nothing drawn: an idle window uses no CPU and submits no frames.
- Text offsets are UTF-8 bytes on code point boundaries. Caret movement and deletion work on grapheme clusters.

## Input methods

Follow "Rules for the Wayland backend" in `docs/design.md` exactly; each rule prevents a bug seen in a real app. The
ones easiest to break:

- Apply a `done` in the protocol's order, as one edit, which undo never splits.
- Delete lengths are bytes of the real document, never converted through an old snapshot.
- Report every change to text, cursor or selection in the same event dispatch, whatever caused it.
- text-input-v3 versions 1 and 2 must both work. Umbriel offers version 1.

An input-method bug fix starts with a unit test that replays the event sequence.

## Names of other projects

Never name the user's private projects in code, comments, docs, tests or commit messages: this repository is meant to be
public. Write about them in general terms, such as "an input method" or "a settings app".

## Sample text

Demos, tests and docs use English for their labels, examples and sample text. Vietnamese is only for what needs it:
typing and input methods, and what is about its characters, such as tests of UTF-8 offsets, font fallback and search
without diacritics.

## Dependencies

- System libraries found through pkg-config. No Skia, Boost, Pango, Qt or GTK.
- Ask before adding a dependency. A header-only one may be included from a single `.cpp` only.
- A new C library's headers also go in the first `IncludeCategories` regex in `.clang-format`.

## Code style

Google C++ Style with a few deviations. Read `.claude/rules/cpp-style.md` before writing C++; `.clang-format` and
`.clang-tidy` check a part of it. The build has `-fno-exceptions -fno-rtti`; anything that can fail returns
`std::expected`.
