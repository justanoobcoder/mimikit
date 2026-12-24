{
  lib,
  stdenv,
  dbus,
  dejavu_fonts,
  doctest,
  fontconfig,
  freetype,
  fribidi,
  glslang,
  harfbuzz,
  inter,
  libglvnd,
  libjpeg,
  libpng,
  libunibreak,
  libwebp,
  libxkbcommon,
  linkFarm,
  lunasvg,
  mesa,
  meson,
  ninja,
  noto-fonts-color-emoji,
  pkg-config,
  plutovg,
  python3,
  systemdLibs,
  vulkan-headers,
  vulkan-loader,
  vulkan-memory-allocator,
  vulkan-validation-layers,
  wayland,
  wayland-protocols,
  wayland-scanner,
}:

stdenv.mkDerivation {
  pname = "mimikit";
  version = "0.1.0";

  src = lib.fileset.toSource {
    root = ../.;
    fileset = lib.fileset.unions [
      ../demo
      ../include
      ../meson.build
      ../src
      ../tests
    ];
  };

  nativeBuildInputs = [
    glslang
    meson
    ninja
    pkg-config
    python3
    wayland-scanner
  ];

  buildInputs = [
    fontconfig
    freetype
    fribidi
    harfbuzz
    # For EGL and OpenGL ES.
    libglvnd
    # For libturbojpeg.
    libjpeg
    libpng
    libunibreak
    libwebp
    libxkbcommon
    lunasvg
    # lunasvg.pc requires it.
    plutovg
    # For sd-bus.
    systemdLibs
    vulkan-headers
    vulkan-loader
    vulkan-memory-allocator
    wayland
    wayland-protocols
  ];

  checkInputs = [ doctest ];
  nativeCheckInputs = [ dbus ];

  # Tests render on the CPU with fixed fonts, so they give the same pixels everywhere, and run with
  # validation.
  env = {
    MIMIKIT_TEST_FONTS = linkFarm "mimikit-test-fonts" {
      "DejaVuSans.ttf" = "${dejavu_fonts}/share/fonts/truetype/DejaVuSans.ttf";
      "DejaVuSans-Bold.ttf" = "${dejavu_fonts}/share/fonts/truetype/DejaVuSans-Bold.ttf";
      "Inter.ttc" = "${inter}/share/fonts/truetype/Inter.ttc";
      "InterVariable.ttf" = "${inter}/share/fonts/truetype/InterVariable.ttf";
      "NotoColorEmoji.ttf" = "${noto-fonts-color-emoji}/share/fonts/noto/NotoColorEmoji.ttf";
    };
    MIMIKIT_TEST_ICD = "${mesa}/share/vulkan/icd.d/lvp_icd.${stdenv.hostPlatform.parsed.cpu.name}.json";
    MIMIKIT_TEST_EGL_VENDOR = "${mesa}/share/glvnd/egl_vendor.d/50_mesa.json";
    VK_ADD_LAYER_PATH = "${vulkan-validation-layers}/share/vulkan/explicit_layer.d";
  };

  mesonFlags = [ "-Dwerror=true" ];

  doCheck = true;

  meta = {
    description = "GUI library for native desktop apps, Wayland first";
    homepage = "https://github.com/justanoobcoder/mimikit";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
