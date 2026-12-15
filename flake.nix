{
  description = "FEZ in VR: the FEZ synth core with an OpenXR front end (SDL3 GPU + OpenXR)";

  inputs = {
    # The NixOS release Signi (the machine with the headset) runs, and flake.lock pins the same commit as Signi's system, so
    # what Signi has already built (llama.cpp for CUDA, for one) is used as it is, not built again. Move both together.
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.11";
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

      # Our patches to FEZ (fez-patches/README.md): every *.patch there, in name order. Changes on their way to Jon as pull
      # requests, kept here while an experiment needs them; the list is empty when there are none.
      fezPatches = pkgs: map (name: ./fez-patches + "/${name}") (builtins.sort builtins.lessThan
        (builtins.filter (pkgs.lib.hasSuffix ".patch") (builtins.attrNames (builtins.readDir ./fez-patches))));

      # FEZ as a library: libfez.a (the core and the screens, the same files FEZ's own tests build: no SDL, MIDI or OSC),
      # every header and a pkg-config file (`pkg-config fez`), from FEZ's own `make lib` and `make install-lib`. The check runs
      # FEZ's own test suite, with our patches applied if there are any (a patched FEZ calls itself, for example, 0.6.1+N: N
      # patches). FEZ's Makefile compiles with -ffp-contract=off: fused multiply-add would change the Lorenz attractor and the filters.
      fez = pkgs: pkgs.stdenv.mkDerivation {
        pname = "fez";
        version = pkgs.lib.fileContents "${fez-src}/VERSION"
          + pkgs.lib.optionalString (fezPatches pkgs != [ ]) "+${toString (builtins.length (fezPatches pkgs))}";
        src = fez-src;
        patches = fezPatches pkgs;
        buildFlags = [ "lib" ];
        makeFlags = [ "VERSION=$(version)" ];   # the version FEZ builds in and fez.pc gives, with the +N
        enableParallelBuilding = true;
        doCheck = true;
        checkPhase = "make test";
        installPhase = ''
          runHook preInstall
          make install-lib PREFIX=$out VERSION=$version
          runHook postInstall
        '';
      };

      # The app itself: this repository's Makefile, against the three above. The check is `make test`.
      fez-xr = pkgs: pkgs.stdenv.mkDerivation {
        pname = "fez-xr";
        version = "0.1-fez${(fez pkgs).version}";
        src = self;
        nativeBuildInputs = [ pkgs.pkg-config pkgs.glslang ];
        buildInputs = [ (sdl3xr pkgs) pkgs.openxr-loader (fez pkgs) ];
        doCheck = true;
        checkPhase = "make test";
        installPhase = "install -Dm755 fez-xr $out/bin/fez-xr";
        meta.mainProgram = "fez-xr";
      };

      # `nix run .#sim`: the app on Monado's simulated headset, no headset or screen needed (tools/sim.sh, with Monado on
      # the path). Arguments go to fez-xr: `nix run .#sim -- --shot left.ppm`.
      sim = pkgs: pkgs.writeShellScriptBin "fez-xr-sim" ''
        export PATH=${pkgs.lib.makeBinPath [ pkgs.monado pkgs.coreutils pkgs.bash ]}:$PATH
        export MONADO_RUNTIME_JSON=${pkgs.monado}/share/openxr/1/openxr_monado.json
        export SIM_LOG=''${SIM_LOG:-''${XDG_RUNTIME_DIR:-/tmp}/fez-xr-monado.log}
        exec bash ${./tools/sim.sh} ${fez-xr pkgs}/bin/fez-xr "$@"
      '';

      # `nix run .#record`: record the lines in blocks/speech.txt in the headset while FEZ plays (src/speech.h). One set only:
      # `nix run .#record -- drone`. Arguments after the set go to fez-xr: `nix run .#record -- all --mic Valve`.
      record = pkgs: pkgs.writeShellScriptBin "fez-xr-record" ''
        set=''${1:-all}
        [ $# -gt 0 ] && shift
        exec ${fez-xr pkgs}/bin/fez-xr --lines ${./blocks/speech.txt} --record "$set" "$@"
      '';

      # FEZ by voice (blocks/README.md): fez-play, which tries the changes, and the helper that hears and writes, with all it needs: Python
      # with Anthropic's SDK, whisper.cpp and its model, FEZ's manual. Only `nix run .#talk` has these; fez-xr itself does not.
      fez-play = pkgs: pkgs.stdenv.mkDerivation {
        pname = "fez-play"; version = "0";
        src = ./.;
        nativeBuildInputs = [ pkgs.pkg-config ];
        buildInputs = [ (fez pkgs) ];
        buildFlags = [ "blocks" ];
        installPhase = "install -Dm755 build/fez-play $out/bin/fez-play";
      };
      python = pkgs: pkgs.python3.withPackages (ps: [ ps.anthropic ]);
      # Whisper's model, the package option whisperModel: "base.en" (the default: 148 MB, quick enough on the processor) or
      # "small.en" (488 MB: it heard best of the three in blocks/README.md, but wants a graphics card to be quick).
      whisper-model = pkgs: name:
        let
          hashes = {
            "base.en" = "sha256-oDd5yG3zMjB19eeWyyzlAp8A7Ihp7uP9+4l6/jbG0AI=";
            "small.en" = "sha256-xhONbVjsyDIgl+D5h8MvG+i7ChhTKj+I9zTRu/nEHl0=";
          };
        in pkgs.fetchurl {
          url = "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-${name}.bin";
          hash = hashes.${name} or (throw "fez-xr: whisperModel is \"${name}\"; it must be one of ${toString (builtins.attrNames hashes)}");
        };
      # whisper.cpp built for one backend, the hardware it hears on: "cpu" (the default, and the only one in nixpkgs' binary
      # cache), "cuda" (an NVIDIA card), "vulkan" (most other cards) or "rocm" (an AMD card). whisper.cpp uses the card by itself
      # when it was built for one. CUDA is not free software, so nixpkgs refuses it unless allowed: the CUDA build comes from a
      # nixpkgs that allows it, for whisper.cpp alone, and is compiled on the machine (it takes a while the first time).
      # cudaCapabilities: the cards it is compiled for, as nixpkgs' config.cudaCapabilities ("8.9" is an RTX 40x0 or RTX Ada);
      # null compiles for every card nixpkgs knows, which takes much longer. whisper.cpp hears through llama.cpp's ggml, so a
      # machine whose own configuration has the same nixpkgs, llama-cpp.override { cudaSupport = true; } and the same
      # capabilities (Signi's) already has that llama.cpp built, and only whisper.cpp is compiled.
      whisper = pkgs: backend: cudaCapabilities:
        let
          unfree = import nixpkgs {
            inherit (pkgs) system;
            config = { allowUnfree = true; } // pkgs.lib.optionalAttrs (cudaCapabilities != null) { inherit cudaCapabilities; };
          };
          builds = {
            cpu = pkgs.whisper-cpp;
            cuda = unfree.whisper-cpp.override { cudaSupport = true; };
            vulkan = pkgs.whisper-cpp.override { vulkanSupport = true; };
            rocm = pkgs.whisper-cpp.override { rocmSupport = true; };
          };
        in builds.${backend} or (throw "fez-xr: whisperBackend is \"${backend}\"; it must be one of ${toString (builtins.attrNames builds)}");
      # The helper starts whisper-server from this whisper.cpp, and keeps it running while it runs (blocks/helper.py).
      helper = pkgs: { whisperBackend ? "cpu", cudaCapabilities ? null, whisperModel ? "base.en" }: pkgs.writeShellScriptBin "fez-xr-helper" ''
        export PATH=${pkgs.lib.makeBinPath [ (whisper pkgs whisperBackend cudaCapabilities) ]}:$PATH
        export WHISPER_MODEL=${whisper-model pkgs whisperModel} FEZ_MANUAL=${fez-src}/docs/manual.html FEZ_PLAY=${fez-play pkgs}/bin/fez-play
        exec ${python pkgs}/bin/python3 ${./blocks}/helper.py
      '';
      # The sky `nix run` puts round the room: Rogland Clear Night, from Poly Haven (polyhaven.com, CC0), turned so that the Milky Way's
      # arch is straight ahead, as a PNG, which SDL reads by itself. `-- --sky other.png` has another, `-- --sky none` the dark.
      sky = pkgs: pkgs.runCommand "fez-xr-sky.png" { nativeBuildInputs = [ pkgs.imagemagick ]; } ''
        magick ${pkgs.fetchurl {
          name = "rogland_clear_night.jpg";
          url = "https://dl.polyhaven.org/file/ph-assets/HDRIs/extra/Tonemapped%20JPG/rogland_clear_night.jpg";
          hash = "sha256-GdWdTsilWpi935+VEf3qWN2H9akMv9VQ3oyUb4LrAV0=";
        }} -roll -1475+0 -depth 8 png24:$out
      '';
      with-sky = pkgs: pkgs.writeShellScriptBin "fez-xr-with-sky" ''
        exec ${fez-xr pkgs}/bin/fez-xr --sky ${sky pkgs} "$@"
      '';

      # `nix run .#talk`: the app, with the patch changed by voice. Arguments go to fez-xr: `nix run .#talk -- --mic Valve`.
      # `nix run .#talk-cuda` hears on Signi's card (an RTX 4000 Ada, CUDA capability 8.9), with small.en: on the card it is nearly
      # as quick as base.en, and heard best (Josh, 14 Dec 2026). Elsewhere, choose with the package's
      # options: `fez-xr.packages.x86_64-linux.talk.override { whisperBackend = "cuda"; cudaCapabilities = [ "8.6" ]; }`,
      # and whisperModel = "small.en" for the model that hears best (see `whisper` and `whisper-model` above for the choices).
      signi-cuda = { whisperBackend = "cuda"; cudaCapabilities = [ "8.9" ]; whisperModel = "small.en"; };
      talk = pkgs: args: pkgs.writeShellScriptBin "fez-xr-talk" ''
        exec ${with-sky pkgs}/bin/fez-xr-with-sky --talk ${helper pkgs args}/bin/fez-xr-helper "$@"
      '';
    in {
      packages = forAll (pkgs: {
        default = fez-xr pkgs;
        fez-xr = fez-xr pkgs;
        sim = sim pkgs;
        fez-play = fez-play pkgs;      # tries changes to a patch (blocks/fez_play.c): fez-distill uses it too
        helper = pkgs.lib.makeOverridable (helper pkgs) { };   # .override { whisperBackend = "cuda"; }, as talk
        talk = pkgs.lib.makeOverridable (talk pkgs) { };
        talk-cuda = talk pkgs signi-cuda;
        sky = sky pkgs;
        sdl3xr = sdl3xr pkgs;
        fez = fez pkgs;
      });

      # `nix flake check`: everything built, so FEZ's tests and ours
      checks = forAll (pkgs: {
        fez = fez pkgs;
        fez-xr = fez-xr pkgs;
        # the voice helper's own tests, and the cases' checks against our own changes (no model is asked)
        blocks = pkgs.runCommand "fez-xr-blocks-tests" { FEZ_PLAY = "${fez-play pkgs}/bin/fez-play"; FEZ_MANUAL = "${fez-src}/docs/manual.html"; } ''
          cd ${./blocks}
          export PYTHONDONTWRITEBYTECODE=1
          ${python pkgs}/bin/python3 test_helper.py
          ${python pkgs}/bin/python3 eval.py --reference
          touch $out
        '';
      });

      # `nix run`: the app on the active OpenXR runtime (start SteamVR first). `nix run .#sim`: on a simulated headset.
      apps = forAll (pkgs: {
        default = { type = "app"; program = "${with-sky pkgs}/bin/fez-xr-with-sky"; };
        sim = { type = "app"; program = "${sim pkgs}/bin/fez-xr-sim"; };
        talk = { type = "app"; program = "${talk pkgs { }}/bin/fez-xr-talk"; };
        talk-cuda = { type = "app"; program = "${talk pkgs signi-cuda}/bin/fez-xr-talk"; };
        record = { type = "app"; program = "${record pkgs}/bin/fez-xr-record"; };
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
        # `nix develop .#blocks`: the experiment in FEZ by voice (blocks/README.md). Python with Anthropic's SDK
        # for patchwriter.py, FEZ for the checker, and FEZ's manual, which the model is given to learn the language from.
        blocks = pkgs.mkShell {
          packages = [
            pkgs.gnumake pkgs.pkg-config
            (pkgs.python3.withPackages (ps: [ ps.anthropic ps.numpy ps.scipy ]))
            pkgs.whisper-cpp            # whisper-cli: speech recognition on this machine, for transcribe.py
          ];
          buildInputs = [ (fez pkgs) ];
          FEZ_MANUAL = "${fez-src}/docs/manual.html";
        };
      });
    };
}
