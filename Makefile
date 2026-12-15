# FEZ in VR: this directory's OpenXR front end on FEZ's core and screens. Run inside `nix develop`, which supplies FEZ (as
# libfez.a, built by the flake from Jon's repository and tested there with FEZ's own suite), SDL3 with OpenXR, the OpenXR
# loader, glslangValidator and Monado.
#
#   make            build ./fez-xr
#   make run        run it on the active OpenXR runtime (SteamVR with the Index: start SteamVR first)
#   make sim        run it on Monado's simulated headset, with no headset and no screen; saves sim-left-eye.ppm
#   make blocks     build/fez-play, which tries a model's changes to a patch (see blocks/README.md)
#   make test       our tests (test/: the glide, the theremin, the Lorenz view, the cellular drum, the scope arc, the patch rack, the block board, the speech recorder, changes to a patch and FEZ by voice); FEZ's own run when the flake builds it

CC      ?= cc
# -Wno-missing-field-initializers: OpenXR's own style is `XrFoo info = { XR_TYPE_FOO };`, the type set and the rest zero
CFLAGS  ?= -std=c99 -D_DEFAULT_SOURCE -O2 -g -Wall -Wextra -Wno-missing-field-initializers -ffp-contract=off
FEZ_CFLAGS := $(shell pkg-config --cflags fez)
FEZ_LIBS   := $(shell pkg-config --libs fez)
# Which FEZ we build against: its store path is in the flags. After `nix flake update fez-src` the path changes, but every
# file in the Nix store is dated 1970, so make would never see the new FEZ as newer and would keep programs linked with the
# old one. So the flags are written to build/fez.stamp, rewritten only when they differ (as make reads this file), and
# everything that links FEZ depends on the stamp: a new FEZ rebuilds it all.
FEZ_STAMP  := build/fez.stamp
$(shell mkdir -p build; echo '$(FEZ_CFLAGS) $(FEZ_LIBS)' | cmp -s - $(FEZ_STAMP) || echo '$(FEZ_CFLAGS) $(FEZ_LIBS)' > $(FEZ_STAMP))
XCFLAGS     = $(shell pkg-config --cflags sdl3 openxr)
XLIBS       = $(shell pkg-config --libs sdl3 openxr) -lm

SRC      := $(wildcard src/*.c)
SHADERS  := build/scene_vert.h build/scene_frag.h build/sky_vert.h build/sky_frag.h

fez-xr: $(SRC) $(SHADERS) src/*.h $(FEZ_STAMP)
	$(CC) $(CFLAGS) $(FEZ_CFLAGS) -Isrc -Ibuild $(XCFLAGS) $(SRC) -o $@ $(FEZ_LIBS) $(XLIBS)

# GLSL to SPIR-V, written as a C array named after the file (scene.vert -> scene_vert)
build/%_vert.h: shaders/%.vert
	@mkdir -p build
	glslangValidator -V --quiet --vn $*_vert $< -o $@
build/%_frag.h: shaders/%.frag
	@mkdir -p build
	glslangValidator -V --quiet --vn $*_frag $< -o $@

run: fez-xr
	./fez-xr

# Monado with no display and a simulated headset; pretend hands play the theremin; the left eye is saved after a second.
sim: fez-xr
	./tools/sim.sh ./fez-xr --shot sim-left-eye.ppm

# ours, against a real FEZ synth (no headset or GPU needed)
test: build/test_glide build/test_theremin build/test_lorenz build/test_cellular build/test_scope_arc build/test_rack build/test_board build/test_speech build/test_changes build/test_talk
	./build/test_glide
	./build/test_theremin
	./build/test_lorenz
	./build/test_cellular
	./build/test_scope_arc
	./build/test_rack
	./build/test_board
	./build/test_speech
	./build/test_changes
	./build/test_talk

build/test_glide: test/test_glide.c src/glide.c src/glide.h $(FEZ_STAMP)
	@mkdir -p build
	$(CC) $(CFLAGS) $(FEZ_CFLAGS) -Isrc src/glide.c test/test_glide.c -o $@ $(FEZ_LIBS)

# (theremin.c, lorenz.c, cellular.c, scope_arc.c and rack.c draw through scene.c, which uses SDL's GPU API, so these link SDL; no test draws)
build/test_theremin: test/test_theremin.c src/theremin.c src/theremin.h src/glide.c src/glide.h src/scene.c src/scene.h $(SHADERS) $(FEZ_STAMP)
	@mkdir -p build
	$(CC) $(CFLAGS) $(FEZ_CFLAGS) -Isrc -Ibuild $(XCFLAGS) src/theremin.c src/glide.c src/scene.c test/test_theremin.c -o $@ $(FEZ_LIBS) $(XLIBS)

build/test_lorenz: test/test_lorenz.c src/lorenz.c src/lorenz.h src/scene.c src/scene.h $(SHADERS) $(FEZ_STAMP)
	@mkdir -p build
	$(CC) $(CFLAGS) $(FEZ_CFLAGS) -Isrc -Ibuild $(XCFLAGS) src/lorenz.c src/scene.c test/test_lorenz.c -o $@ $(FEZ_LIBS) $(XLIBS)

build/test_cellular: test/test_cellular.c src/cellular.c src/cellular.h src/scene.c src/scene.h $(SHADERS) $(FEZ_STAMP)
	@mkdir -p build
	$(CC) $(CFLAGS) $(FEZ_CFLAGS) -Isrc -Ibuild $(XCFLAGS) src/cellular.c src/scene.c test/test_cellular.c -o $@ $(FEZ_LIBS) $(XLIBS)

build/test_scope_arc: test/test_scope_arc.c src/scope_arc.c src/scope_arc.h src/scene.c src/scene.h $(SHADERS) $(FEZ_STAMP)
	@mkdir -p build
	$(CC) $(CFLAGS) $(FEZ_CFLAGS) -Isrc -Ibuild $(XCFLAGS) src/scope_arc.c src/scene.c test/test_scope_arc.c -o $@ $(FEZ_LIBS) $(XLIBS)

build/test_rack: test/test_rack.c src/rack.c src/rack.h src/scene.c src/scene.h $(SHADERS) $(FEZ_STAMP)
	@mkdir -p build
	$(CC) $(CFLAGS) $(FEZ_CFLAGS) -Isrc -Ibuild $(XCFLAGS) src/rack.c src/scene.c test/test_rack.c -o $@ $(FEZ_LIBS) $(XLIBS)

build/test_speech: test/test_speech.c src/speech.c src/speech.h src/text.c src/text.h $(FEZ_STAMP)
	@mkdir -p build
	$(CC) $(CFLAGS) $(FEZ_CFLAGS) -Isrc $(XCFLAGS) src/speech.c src/text.c test/test_speech.c -o $@ $(FEZ_LIBS) $(XLIBS)

build/test_board: test/test_board.c src/board.c src/board.h src/scene.c src/scene.h $(SHADERS) $(FEZ_STAMP)
	@mkdir -p build
	$(CC) $(CFLAGS) $(FEZ_CFLAGS) -Isrc -Ibuild $(XCFLAGS) src/board.c src/scene.c test/test_board.c -o $@ $(FEZ_LIBS) $(XLIBS)

build/test_changes: test/test_changes.c src/changes.c src/changes.h $(FEZ_STAMP)
	@mkdir -p build
	$(CC) $(CFLAGS) $(FEZ_CFLAGS) -Isrc src/changes.c test/test_changes.c -o $@ $(FEZ_LIBS) -lm

build/test_talk: test/test_talk.c src/talk.c src/talk.h src/changes.c src/changes.h src/text.c src/text.h $(FEZ_STAMP)
	@mkdir -p build
	$(CC) $(CFLAGS) $(FEZ_CFLAGS) -Isrc $(XCFLAGS) src/talk.c src/changes.c src/text.c test/test_talk.c -o $@ $(FEZ_LIBS) $(XLIBS)

clean:
	rm -rf fez-xr build sim-left-eye.ppm

.PHONY: run sim test blocks clean

# Tries a model's changes to a patch (blocks/README.md): FEZ's core and our changes.c only, no SDL
blocks: build/fez-play
build/fez-play: blocks/fez_play.c src/changes.c src/changes.h $(FEZ_STAMP)
	@mkdir -p build
	$(CC) $(CFLAGS) $(FEZ_CFLAGS) -Isrc blocks/fez_play.c src/changes.c -o $@ $(FEZ_LIBS) -lm
