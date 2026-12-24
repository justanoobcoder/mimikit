{
  description = "mimikit - a GUI library for native desktop apps, Wayland first";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAllSystems = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
    in
    {
      packages = forAllSystems (pkgs: {
        default = pkgs.callPackage ./nix/package.nix { };
      });

      checks = forAllSystems (pkgs: {
        default = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
      });

      devShells = forAllSystems (pkgs: {
        default = pkgs.mkShell {
          inputsFrom = [ self.packages.${pkgs.stdenv.hostPlatform.system}.default ];
          packages = [
            # To try the accessibility backend against the real registry.
            pkgs.at-spi2-core
            pkgs.doxygen
            # The major version of clice, the language server, so that the editor and ninja agree.
            pkgs.llvmPackages_23.clang-tools
          ];
          # _FORTIFY_SOURCE needs optimization, and debug builds have none.
          hardeningDisable = [ "fortify" ];
          inherit (self.packages.${pkgs.stdenv.hostPlatform.system}.default)
            MIMIKIT_TEST_EGL_VENDOR
            MIMIKIT_TEST_FONTS
            MIMIKIT_TEST_ICD
            VK_ADD_LAYER_PATH
            ;
        };
      });

      formatter = forAllSystems (pkgs: pkgs.nixfmt);
    };
}
