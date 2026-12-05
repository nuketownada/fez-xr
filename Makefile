# FEZ in VR. Builds the FEZ core and screens from the fez/ submodule (the same files Jon's Makefile builds, minus the
# desktop's SDL2 shell) with this directory's OpenXR front end. Run inside `nix develop`, which supplies SDL3 with OpenXR,
# the OpenXR loader, glslangValidator and Monado.
#
#   make            build ./fez-xr
#   make run        run it on the active OpenXR runtime (SteamVR with the Index: start SteamVR first)
#   make sim        run it on Monado's simulated headset, with no headset and no screen; saves sim-left-eye.ppm
#   make test       FEZ's own tests (fez/), then ours (test/: the glide and the Lorenz view)

CC      ?= cc
# -Wno-missing-field-initializers: OpenXR's own style is `XrFoo info = { XR_TYPE_FOO };`, the type set and the rest zero
CFLAGS  ?= -std=c99 -D_DEFAULT_SOURCE -O2 -g -Wall -Wextra -Wno-missing-field-initializers -ffp-contract=off
PKGS    := sdl3 openxr
XCFLAGS := $(shell pkg-config --cflags $(PKGS))
XLIBS   := $(shell pkg-config --libs $(PKGS)) -lm

FEZ_CORE := $(wildcard fez/core/*.c)
FEZ_UI   := $(filter-out fez/desk/main.c fez/desk/midi.c fez/desk/osc.c,$(wildcard fez/desk/*.c))
SRC      := $(wildcard src/*.c)
SHADERS  := build/scene_vert.h build/scene_frag.h
VERSION  := $(shell cat fez/VERSION)

fez-xr: $(FEZ_CORE) $(FEZ_UI) $(SRC) $(SHADERS) src/*.h fez/core/*.h fez/desk/*.h
	$(CC) $(CFLAGS) -DFEZ_VERSION='"$(VERSION)"' -Ifez/core -Ifez/desk -Isrc -Ibuild $(XCFLAGS) $(FEZ_CORE) $(FEZ_UI) $(SRC) -o $@ $(XLIBS)

# GLSL to SPIR-V, written as a C array named after the file (scene.vert -> scene_vert)
build/scene_vert.h: shaders/scene.vert
	@mkdir -p build
	glslangValidator -V --quiet --vn scene_vert $< -o $@
build/scene_frag.h: shaders/scene.frag
	@mkdir -p build
	glslangValidator -V --quiet --vn scene_frag $< -o $@

run: fez-xr
	./fez-xr

# Monado with no display and a simulated headset; pretend hands play the theremin; the left eye is saved after a second.
sim: fez-xr
	./tools/sim.sh ./fez-xr --shot sim-left-eye.ppm

# FEZ's own tests, then ours against a real FEZ synth (no headset or GPU needed)
test: build/test_glide build/test_lorenz
	$(MAKE) -C fez test
	./build/test_glide
	./build/test_lorenz

build/test_glide: test/test_glide.c src/glide.c src/glide.h $(FEZ_CORE) fez/core/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Ifez/core -Isrc $(FEZ_CORE) src/glide.c test/test_glide.c -o $@ -lm

# (lorenz.c draws through scene.c, which uses SDL's GPU API, so this one links SDL; the test never draws)
build/test_lorenz: test/test_lorenz.c src/lorenz.c src/lorenz.h src/scene.c src/scene.h $(SHADERS) $(FEZ_CORE) fez/core/*.h fez/desk/gfx.c
	@mkdir -p build
	$(CC) $(CFLAGS) -Ifez/core -Ifez/desk -Isrc -Ibuild $(XCFLAGS) $(FEZ_CORE) fez/desk/gfx.c src/lorenz.c src/scene.c test/test_lorenz.c -o $@ $(XLIBS)

clean:
	rm -rf fez-xr build sim-left-eye.ppm

.PHONY: run sim test clean
