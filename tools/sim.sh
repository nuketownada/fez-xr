#!/usr/bin/env bash
# Run a program against Monado with no headset and no screen: the null compositor and the simulated headset. For testing
# on a machine with a GPU but no VR. Needs `nix develop` (it sets MONADO_RUNTIME_JSON and puts monado-service on the PATH).
#
#   tools/sim.sh ./fez-xr --shot sim-left-eye.ppm
#
# FEZXR_FAKE_HANDS=1 is set (SIM_HANDS=0 to leave it out), so the theremin has hands to play with. The program's audio goes nowhere (SDL's
# dummy driver), unless SDL_AUDIO_DRIVER says otherwise: with `disk`, SDL_AUDIO_DISK_INPUT_FILE is what the microphone hears.
set -u
: "${MONADO_RUNTIME_JSON:?run this inside nix develop}"
LOG=${SIM_LOG:-build/monado.log}
RUN=${XDG_RUNTIME_DIR:-/tmp}
mkdir -p "$(dirname "$LOG")"
# A library path from the calling shell can mix libraries from another glibc into Monado's; it needs none.
unset LD_LIBRARY_PATH
# 1) A Monado that was killed leaves its socket and pid file behind, and the next one cannot start. Clear them if their
#    process is gone (a live Monado is left alone: then this script uses it).
if [ -e "$RUN/monado.pid" ] && ! kill -0 "$(cat "$RUN/monado.pid")" 2>/dev/null; then rm -f "$RUN/monado_comp_ipc" "$RUN/monado.pid"; fi
MONADO=
if [ ! -S "$RUN/monado_comp_ipc" ]; then
  # 2) Monado watches its standard input, and /dev/null cannot be watched that way, so it reads from a quiet pipe.
  exec 3< <(sleep 3600); QUIET=$!
  XRT_COMPOSITOR_NULL=1 SIMULATED_ENABLE=1 monado-service > "$LOG" 2>&1 <&3 &
  MONADO=$!
  # (Monado ignores SIGINT here and leaves its socket after SIGTERM, so it is ended and the socket cleared by hand.)
  trap 'kill $MONADO $QUIET 2>/dev/null; wait $MONADO 2>/dev/null; rm -f "$RUN/monado_comp_ipc" "$RUN/monado.pid"' EXIT
  for _ in $(seq 100); do [ -S "$RUN/monado_comp_ipc" ] && break; sleep 0.1; done
  [ -S "$RUN/monado_comp_ipc" ] || { echo "sim.sh: Monado did not start; see $LOG" >&2; exit 1; }
fi
FAKE=; [ "${SIM_HANDS:-1}" = 1 ] && FAKE=1
XR_RUNTIME_JSON=$MONADO_RUNTIME_JSON SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=${SDL_AUDIO_DRIVER:-dummy} timeout 60 env ${FAKE:+FEZXR_FAKE_HANDS=1} "$@"
