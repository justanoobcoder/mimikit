{
  lib,
  stdenv,
  doctest,
  meson,
  ninja,
  pkg-config,
  python3,
}:

stdenv.mkDerivation {
  pname = "mimikit";
  version = "0.1.0";

  src = lib.fileset.toSource {
    root = ../.;
    fileset = lib.fileset.unions [
      ../include
      ../meson.build
      ../src
      ../tests
    ];
  };

  nativeBuildInputs = [
    meson
    ninja
    pkg-config
    python3
  ];

  checkInputs = [ doctest ];

  mesonFlags = [ "-Dwerror=true" ];

  doCheck = true;

  meta = {
    description = "GUI library for native desktop apps, Wayland first";
    homepage = "https://github.com/justanoobcoder/mimikit";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
  };
}
