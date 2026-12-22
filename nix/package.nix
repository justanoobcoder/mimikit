{
  lib,
  stdenv,
  doctest,
  glslang,
  mesa,
  meson,
  ninja,
  pkg-config,
  python3,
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
    vulkan-headers
    vulkan-loader
    vulkan-memory-allocator
    wayland
    wayland-protocols
  ];

  checkInputs = [ doctest ];

  # Tests render on the CPU, so they give the same pixels everywhere, and run with validation.
  env = {
    MIMIKIT_TEST_ICD = "${mesa}/share/vulkan/icd.d/lvp_icd.${stdenv.hostPlatform.parsed.cpu.name}.json";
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
