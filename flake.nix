{
  description = "FEZ in VR: the FEZ synth core with an OpenXR front end (SDL3 GPU + OpenXR)";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
    # SDL's OpenXR support (SDL_openxr.h, SDL_CreateGPUXRSession ...) is on SDL's main branch and will ship in SDL 3.6. Until
    # then this pins one commit of main; move it on deliberately, since the XR API may still change before the release.
    sdl-src = {
      url = "github:libsdl-org/SDL/18772bbdd2981aee5e8eec36a0553c7554008757";
      flake = false;
    };
    # FEZ itself, Jon's repository as it is (its source only, not its flake). flake.lock pins the commit:
    # `nix flake update fez-src` moves it on; `nix develop --override-input fez-src path:../fez` builds against a local checkout.
    fez-src = {
      url = "github:jonphilpott/fez";
      flake = false;
    };
  };

  outputs = { self, nixpkgs, sdl-src, fez-src }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      forAll = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});

      # nixpkgs' SDL3, built from the pinned main commit with OpenXR on. SDL loads the OpenXR loader by name at run time, so
      # the name is replaced by its store path (as nixpkgs already does for libvulkan). The loader then finds the active
      # runtime the usual way: ~/.config/openxr/1/active_runtime.json (SteamVR sets it), or XR_RUNTIME_JSON.
      sdl3xr = pkgs: (pkgs.sdl3.overrideAttrs (old: {
        version = "3.5.0-main-${builtins.substring 0 7 sdl-src.rev}";
        src = sdl-src;
        postPatch = (old.postPatch or "") + ''
          substituteInPlace src/gpu/xr/SDL_openxrdyn.c \
            --replace-fail '"libopenxr_loader.so.1"' '"${pkgs.openxr-loader}/lib/libopenxr_loader.so.1"'
        '';
        cmakeFlags = (old.cmakeFlags or [ ]) ++ [ (pkgs.lib.cmakeBool "SDL_GPU_OPENXR" true) ];
        doCheck = false;   # SDL's own test suite: slow, and it tests SDL, not us
      }));

      # FEZ as a library: the core and the screens (everything in desk/ but the desktop's SDL2 shell, MIDI and OSC, the
      # same set FEZ's own tests build), as libfez.a, with every header and a pkg-config file (`pkg-config fez`). The
      # check runs FEZ's own test suite. -ffp-contract=off as FEZ's Makefile has it: fused multiply-add would change the
      # Lorenz attractor and the filters.
      fez = pkgs: pkgs.stdenv.mkDerivation {
        pname = "fez";
        version = pkgs.lib.fileContents "${fez-src}/VERSION";
        src = fez-src;
        buildPhase = ''
          runHook preBuild
          for f in core/*.c desk/*.c; do
            case "$f" in desk/main.c|desk/midi.c|desk/osc.c) continue ;; esac
            $CC -std=c99 -D_DEFAULT_SOURCE -O2 -g -Wall -ffp-contract=off -DFEZ_VERSION='"'"$version"'"' \
              -Icore -Idesk -c "$f" -o "$(echo "$f" | tr / _).o"
          done
          $AR rcs libfez.a *.o
          runHook postBuild
        '';
        doCheck = true;
        checkPhase = "make test";
        installPhase = ''
          runHook preInstall
          install -Dm644 libfez.a $out/lib/libfez.a
          install -Dm644 -t $out/include/fez core/*.h desk/*.h
          mkdir -p $out/lib/pkgconfig
          cat > $out/lib/pkgconfig/fez.pc <<EOF
          prefix=$out
          Name: fez
          Description: FEZ, the Forth-programmable synth: core and screens
          Version: $version
          Cflags: -I$out/include/fez
          Libs: -L$out/lib -lfez -lm
          EOF
          runHook postInstall
        '';
      };
    in {
      packages = forAll (pkgs: {
        sdl3xr = sdl3xr pkgs;
        fez = fez pkgs;
      });

      devShells = forAll (pkgs: {
        default = pkgs.mkShell {
          packages = [
            pkgs.gnumake
            pkgs.pkg-config
            pkgs.glslang                # glslangValidator: GLSL shaders to SPIR-V
            pkgs.monado                 # an OpenXR runtime with a simulated headset, for testing without one
            pkgs.vulkan-tools           # vulkaninfo
          ];
          buildInputs = [ (sdl3xr pkgs) pkgs.openxr-loader (fez pkgs) ];
          # Monado's runtime, for `make sim` (see README). A real headset uses whatever runtime is active instead.
          MONADO_RUNTIME_JSON = "${pkgs.monado}/share/openxr/1/openxr_monado.json";
        };
      });
    };
}
