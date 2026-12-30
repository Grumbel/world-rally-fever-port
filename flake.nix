# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

{
  description = "World Rally Fever for Linux and DOSBox-X reference";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs, ... }:
    let
      forLinux = nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ];
      versionBase = nixpkgs.lib.fileContents ./VERSION;
      version =
        if nixpkgs.lib.hasInfix "-dev" versionBase
        then "${versionBase}.${toString (self.revCount or 0)}+g${self.shortRev or self.dirtyShortRev or "dirty"}"
        else versionBase;
    in {
      devShells = forLinux (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          dev = import ./nix/dev-commands.nix {
            inherit pkgs;
            game = "wrf";
            libraries = [ pkgs.libuuid pkgs.libglvnd pkgs.vulkan-loader ];
            build = ''
              make -C "$source/src" BUILD="$build" -j"''${NIX_BUILD_CORES:-8}" "$@"
            '';
          };
        in {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.wrf ];
            inherit (dev) shellHook;
            packages = dev.packages ++ [
              pkgs.innoextract
              pkgs.nasm
              pkgs.imagemagick
              (pkgs.python3.withPackages (p: [ p.capstone p.numpy p.pillow ]))
            ];
          };
        });

      checks = forLinux (system:
        let pkgs = nixpkgs.legacyPackages.${system};
        in self.packages.${system} // import ./nix/checks.nix {
          inherit pkgs self version;
          programs = { wrf = self.packages.${system}.wrf; };
        });

      packages = forLinux (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
        in rec {
          wrf = pkgs.stdenv.mkDerivation {
            pname = "wrf";
            inherit version;
            src = pkgs.lib.fileset.toSource {
              root = ./.;
              fileset = pkgs.lib.fileset.unions [ ./src ./tests/unit.c ];
            };
            sourceRoot = "source/src";
            strictDeps = true;
            nativeBuildInputs = [ pkgs.pkg-config ];
            buildInputs = [ pkgs.sdl3 pkgs.libepoxy pkgs.openxr-loader pkgs.libx11 ];
            makeFlags = [ "PREFIX=$(out)" "VERSION=${version}" ];
            enableParallelBuilding = true;
            doCheck = true;
            postInstall = (import ./nix/launcher.nix { inherit pkgs; game = "wrf"; }).install;
            # OpenXR runtimes look for these by name.
            postFixup = ''
              patchelf --add-rpath ${pkgs.lib.makeLibraryPath [ pkgs.libuuid pkgs.libglvnd pkgs.vulkan-loader ]} \
                $out/bin/wrf
            '';
            meta = {
              mainProgram = "wrf";
              license = pkgs.lib.licenses.gpl3Plus;
            };
          };

          wrf-dosbox = pkgs.writeShellApplication {
            name = "wrf-dosbox";
            runtimeInputs = [ pkgs.coreutils pkgs.dosbox-x ];
            text = builtins.readFile ./tools/dosbox.sh;
          };

          extract = pkgs.writeShellApplication {
            name = "wrf-extract";
            runtimeInputs = [ pkgs.coreutils pkgs.innoextract ];
            runtimeEnv.reference = ./tools/reference.sha256;
            text = builtins.readFile ./tools/extract.sh;
          };

          assets = pkgs.writeShellApplication {
            name = "wrf-assets";
            runtimeInputs = [ pkgs.python3 ];
            text = ''exec python3 ${./tools/assets.py} "$@"'';
          };

          default = wrf;
        });
    };
}
