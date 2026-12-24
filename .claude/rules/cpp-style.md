---
paths:
  - "**/*.cpp"
  - "**/*.hpp"
---

# C++ style

The [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html) with the deviations below. This file
sums it up; the guide decides what is not covered here. `.clang-format` and `.clang-tidy` check a part of it.

Names imposed from outside keep their spelling, such as callbacks that a C library names. Never format or lint
generated code (`*-protocol.[ch]`).

## Deviations from the guide

| Guide | Here |
|---|---|
| Extensions `.cc` and `.h` | `.cpp` and `.hpp` |
| Lines of 80 columns | 100 columns |
| Guard `FOO_BAR_BAZ_H_` | `MIMIKIT_<PATH>_<FILE>_HPP_`, with the path under `include/mimikit/` or `src/`: `src/ui/button.hpp` has `MIMIKIT_UI_BUTTON_HPP_`. Headers in `tests/` start with `MIMIKIT_TESTS_` |
| `<filesystem>` is disallowed | `std::filesystem` is allowed |
| Abseil, Protocol Buffers, `LOG(FATAL)` | Not used: the standard library, and `Error` from `mimikit/error.hpp` |
| License boilerplate in each file | None; `LICENSE` covers the repository |

Rules of this project:

- `Prop<T>` and `ThemedColor` have implicit constructors on purpose (`NOLINT(google-explicit-constructor)`).
- In structs meant for designated initializers, every member has an initializer (`Color fill{};`). Otherwise
  `{.gap = 12}` warns about the omitted members under `-Wextra`, also in the code of apps.
- clang-tidy accepts any `snake_case` method, because it cannot recognise accessors. Only accessors and mutators may
  use it; everything else is `PascalCase`.
- Prefer fixing a clang-tidy finding to silencing it. A `NOLINT` names its check and gives the reason.

## Files and headers

- File names are specific and in `snake_case`. `foo_bar.hpp` and `foo_bar.cpp` define `FooBar`.
- Headers are self-contained. Include what you use; never rely on transitive includes.
- `#define` guards, never `#pragma once`. Close with `#endif  // MIMIKIT_UI_BUTTON_HPP_`.
- Include groups, with a blank line between them: the related header, C system headers, C++ standard headers, other
  libraries, project headers. Project headers go by their path from the include root (`"mimikit/signal.hpp"`,
  `"ui/style.hpp"`), never with `.` or `..`.
- Avoid forward declarations; never forward-declare what the project does not own.
- Only short functions (about 10 lines) are defined in headers, apart from templates.
- Tests are `tests/<name>_test.cpp`, listed in `tests/meson.build`.

## Scoping

- All code is in `namespace mimikit`, whose contents are not indented. What a public header needs but apps must not use
  goes in `mimikit::detail`.
- No `using namespace`. Using-declarations and namespace aliases only in `.cpp` files or function bodies.
- What one `.cpp` file needs is in an unnamed namespace. No internal linkage in headers.
- Free functions rather than classes of only static members.
- Locals live in the narrowest scope and are initialized where they are declared.
- Objects with static storage duration are trivially destructible, and `constexpr` or `constinit`: no global
  `std::string`, containers or smart pointers. This includes `thread_local` at namespace scope.
- Mutable global state is a last resort. Prefer state that an object owns and passes on.

## Classes

- Constructors do nothing that can fail and make no virtual calls. Use a factory instead:
  `static std::expected<std::unique_ptr<Foo>, Error> Create(...)`.
- Constructors with one argument and conversion operators are `explicit`.
- State copy and move in `public:` (`= default` or `= delete`).
- `struct` is for passive data without invariants, everything else is a `class` with `private` data members. Prefer a
  named `struct` to `std::pair` and `std::tuple`.
- Composition over inheritance; inheritance is `public`. An override has exactly one of `override` and `final`, and no
  `virtual`.
- Order: `public:`, `protected:`, `private:`. In a section: types, static constants, factories, constructors and
  assignment, destructor, other functions, data members.
- Overload operators only when the meaning is obvious; never `&&`, `||`, `,`, unary `&` or `operator""`.

## Functions

- Return values rather than output parameters. An optional input is a `std::optional`, an optional output a pointer.
- Past about 40 lines, consider splitting a function.
- No default arguments on virtual functions. Trailing return types only where required.

## Language

- **No exceptions and no RTTI**: the build has `-fno-exceptions -fno-rtti`. What can fail returns `std::expected`.
  Check the result of every system and C library call that can fail; drop one on purpose with `static_cast<void>(...)`.
- The library prints nothing itself. Errors go back to the caller or to the app's error handler.
- RAII for all that the code owns: memory, file descriptors, Wayland proxies, xkb state, mappings, GPU objects.
- One owner, a `std::unique_ptr`. `std::shared_ptr` only for a strong reason, such as `Signal<T>`, or immutable data
  that frames and caches share (`std::shared_ptr<const Bitmap>`).
- Never keep a `std::string_view`, `std::span` or `const char*` into a temporary, or into a container that may
  reallocate.
- No C-style casts. Brace-init for arithmetic conversions (`int64_t{x}`), else `static_cast`. `reinterpret_cast` only
  where a C API needs it.
- `int` for ordinary counts, `<cstdint>` types when the size matters, `size_t` for sizes. Never unsigned just to say
  "not negative". Conversions between signed and unsigned sizes and offsets are explicit.
- `nullptr`, never `NULL` or `0`. Prefix `++i`. `using` rather than `typedef`.
- `const` wherever it makes sense in an API; methods are `const` unless they change the logical state.
- `auto` only where it makes the code clearer or safer.
- A lambda that may outlive its scope captures explicitly (`[&foo]`, not `[&]`).
- A `switch` on something other than an enum has a `default:`. Fall-through says `[[fallthrough]];`.
- Avoid macros; one that cannot be avoided is `MIMIKIT_UPPER_CASE`, and never in a public header.
- No compiler extensions, C++20 modules or hand-written coroutines.

## Naming

| Kind | Style | Example |
|---|---|---|
| Types, aliases, enums, concepts, type template parameters | `PascalCase` | `class ButtonWidget` |
| Functions | `PascalCase` | `RequestPaint()` |
| Accessors and mutators | `snake_case` allowed | `line_height()` |
| Variables, parameters, members of structs | `snake_case` | `on_click` |
| Data members of classes | `snake_case_` | `selected_` |
| Constants with static storage, enumerators | `k` + `PascalCase` | `kIconSize`, `ColorScheme::kLight` |
| Namespaces | `snake_case` | `mimikit::detail` |

An abbreviation is written as one word (`ParseUrl`). Avoid those that an outsider would not know.

## Comments

- `//` comments in full sentences that say why, not what.
- A class that is not obvious says what it is for, how to use it, and which thread may use it.
- A function's comment starts with a verb ("Opens the device."). It covers what the signature does not show: ownership,
  whether pointers and references are kept after the call, null, and costly behavior.
- Public headers document every type and function, for app authors.
