"""Checks which headers each part of mimikit may include (docs/design.md, "Layers")."""

import pathlib
import re
import sys

INCLUDE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]', re.MULTILINE)
VULKAN = re.compile(r"^(vulkan/|vk_mem_alloc)")
OPENGL = re.compile(r"^(EGL|GLES[23]|KHR)/|^wayland-egl")
WAYLAND = re.compile(r"^(wayland-|xkbcommon/|linux/)|-client-protocol\.h$")
LINUX = re.compile(r"^(fontconfig|systemd)/")
TEXT = re.compile(r"^(hb|ft2build|freetype/|fribidi|linebreak|graphemebreak|wordbreak|unibreak)")
IMAGE = re.compile(r"^(png|turbojpeg|jpeglib|lunasvg|plutovg|webp/)")
PORTABLE = ("core", "ui", "text", "reactive", "scene", "image")


def problem(path, bracket, header):
    """Returns why the file at `path` (relative to the root) may not include `header`, or None."""
    if path.parts[0] == "include":
        # Standard C++ headers have neither a directory nor an extension.
        standard = bracket == "<" and "/" not in header and "." not in header
        if not standard and not header.startswith("mimikit/"):
            return "public headers include only the standard library and mimikit/"
        return None
    if path.parts[0] != "src":
        return None
    if VULKAN.search(header) and path.parts[1:3] != ("renderer", "vulkan"):
        return "Vulkan belongs in src/renderer/vulkan/"
    if OPENGL.search(header):
        if path.parts[1:3] != ("renderer", "opengl"):
            return "OpenGL and EGL belong in src/renderer/opengl/"
        return None
    if WAYLAND.search(header) and path.parts[1:3] != ("platform", "wayland"):
        return "Wayland belongs in src/platform/wayland/"
    if LINUX.search(header) and path.parts[1:3] != ("platform", "linux"):
        return "fontconfig and systemd belong in src/platform/linux/"
    if TEXT.search(header) and path.parts[1] != "text":
        return "text libraries belong in src/text/"
    if IMAGE.search(header) and path.parts[1] != "image":
        return "image libraries belong in src/image/"
    if path.parts[1] in PORTABLE and header.startswith(("platform/", "renderer/")):
        return f"{path.parts[1]} must not know the platform or the renderer"
    return None


def check(root):
    errors = []
    for top in ("include", "src"):
        for path in sorted((root / top).rglob("*.[ch]pp")):
            relative = path.relative_to(root)
            for bracket, header in INCLUDE.findall(path.read_text()):
                reason = problem(relative, bracket, header)
                if reason:
                    errors.append(f"{relative}: includes {header}: {reason}")
    return errors


def self_test():
    """Proves that the rules reject what they should, so a passing run means something."""
    p = pathlib.PurePosixPath
    assert problem(p("include/mimikit/a.hpp"), "<", "wayland-client.h")
    assert problem(p("include/mimikit/a.hpp"), "<", "ft2build.h")
    assert problem(p("include/mimikit/a.hpp"), '"', "core/b.hpp")
    assert not problem(p("include/mimikit/a.hpp"), "<", "string")
    assert not problem(p("include/mimikit/a.hpp"), '"', "mimikit/b.hpp")
    assert problem(p("src/ui/a.cpp"), "<", "vulkan/vulkan.h")
    assert problem(p("src/ui/a.cpp"), '"', "renderer/renderer.hpp")
    assert problem(p("src/renderer/vulkan/a.cpp"), "<", "wayland-client.h")
    assert problem(p("src/platform/wayland/a.cpp"), "<", "vulkan/vulkan.h")
    assert problem(p("src/renderer/opengl/a.cpp"), "<", "vulkan/vulkan.h")
    assert problem(p("src/renderer/vulkan/a.cpp"), "<", "GLES3/gl3.h")
    assert problem(p("src/platform/wayland/a.cpp"), "<", "wayland-egl.h")
    assert problem(p("src/renderer/opengl/a.cpp"), "<", "wayland-client.h")
    assert not problem(p("src/renderer/opengl/a.cpp"), "<", "EGL/egl.h")
    assert not problem(p("src/renderer/opengl/a.cpp"), "<", "wayland-egl.h")
    assert not problem(p("src/platform/wayland/a.cpp"), '"', "xdg-shell-client-protocol.h")
    assert not problem(p("src/renderer/vulkan/a.cpp"), "<", "vulkan/vulkan.h")
    assert problem(p("src/text/a.cpp"), "<", "fontconfig/fontconfig.h")
    assert problem(p("src/renderer/vulkan/a.cpp"), "<", "ft2build.h")
    assert problem(p("src/platform/wayland/a.cpp"), "<", "systemd/sd-bus.h")
    assert problem(p("src/scene/a.hpp"), "<", "hb.h")
    assert problem(p("src/ui/a.cpp"), "<", "png.h")
    assert problem(p("src/renderer/vulkan/a.cpp"), "<", "turbojpeg.h")
    assert problem(p("src/scene/a.hpp"), "<", "lunasvg.h")
    assert problem(p("src/ui/a.cpp"), "<", "webp/decode.h")
    assert problem(p("src/image/a.cpp"), '"', "renderer/renderer.hpp")
    assert not problem(p("src/image/a.cpp"), "<", "lunasvg.h")
    assert not problem(p("src/platform/linux/a.cpp"), "<", "fontconfig/fontconfig.h")
    assert not problem(p("src/text/a.cpp"), "<", "hb-ot.h")


if __name__ == "__main__":
    self_test()
    found = check(pathlib.Path(sys.argv[1]))
    print("\n".join(found))
    sys.exit(1 if found else 0)
