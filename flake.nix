# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

{
  description = "World Rally Fever for Linux and DOSBox-X reference";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs, ... }:
    let
      forLinux = nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ];
    in {
      devShells = forLinux (system:
        let pkgs = nixpkgs.legacyPackages.${system};
        in {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.wrf ];
            packages = [
              pkgs.innoextract
              pkgs.nasm
              pkgs.imagemagick
              pkgs.gdb
              (pkgs.python3.withPackages (p: [ p.capstone p.numpy p.pillow ]))
            ];
          };
        });

      checks = forLinux (system: {
        inherit (self.packages.${system}) wrf extract assets dosbox;
      });

      packages = forLinux (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          unicorn = pkgs.unicorn.overrideAttrs (old: {
            patches = (old.patches or [ ]) ++ [
              ./nix/unicorn-x86-interrupt.patch
              ./nix/unicorn-fast-writes.patch
            ];
            # Unicorn’s memory test opens an ARM64 engine.
            cmakeFlags = old.cmakeFlags ++ [ "-DUNICORN_ARCH=x86;aarch64" ];
          });
        in rec {
          wrf = pkgs.stdenv.mkDerivation {
            pname = "wrf";
            version = "0.1.0";
            src = pkgs.lib.fileset.toSource {
              root = ./.;
              fileset = pkgs.lib.fileset.unions [ ./src ./tests/unit.c ];
            };
            sourceRoot = "source/src";
            strictDeps = true;
            nativeBuildInputs = [ pkgs.pkg-config ];
            buildInputs = [ pkgs.sdl3 pkgs.libepoxy pkgs.openxr-loader pkgs.libx11 unicorn ];
            makeFlags = [ "PREFIX=$(out)" ];
            enableParallelBuilding = true;
            doCheck = true;
            # OpenXR runtimes look for these by name.
            postFixup = ''
              patchelf --add-rpath ${pkgs.lib.makeLibraryPath [ pkgs.libuuid pkgs.libglvnd pkgs.vulkan-loader ]} \
                $out/bin/wrf
            '';
            meta.mainProgram = "wrf";
          };

          dosbox = pkgs.writeShellApplication {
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
