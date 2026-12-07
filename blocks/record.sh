#!/usr/bin/env bash
# Record the lines in speech.txt, to test speech recognition with FEZ playing in the room (see blocks/README.md).
#
#   record.sh CONDITION [MICROPHONE]
#
# CONDITION names the set: quiet, loud, drone ... MICROPHONE is a PipeWire source, by node name or serial (default: the
# system's default input; `wpctl status` lists them, and `wpctl inspect ID` gives a node's name).
#
# Each line is recorded as it would be in the headset with a talk button: Enter starts it, Enter stops it. Two files a
# line go in fez-speech/CONDITION/ under the directory you run it in:
#   NAME.mic.wav   the microphone, in two channels (an array of two microphones may give one each)
#   NAME.fez.wav   what this machine was playing meanwhile (the default output's monitor). An echo canceller needs it: it
#                  takes a sound it knows out of the recording. It is FEZ alone only if nothing else is playing.
# The names are those of the cases in cases.py, so a transcript can go straight on to the block writer.
set -eu

condition=${1:?usage: record.sh CONDITION [MICROPHONE]}
microphone=${2:-}
lines=${SPEECH_LINES:-$(dirname "$0")/speech.txt}
out=fez-speech/$condition
mkdir -p "$out"

mic_pid= fez_pid=
stop() {                                  # (TERM, not INT: a script's background jobs ignore INT; pw-record finishes its file on either)
  for pid in $mic_pid $fez_pid; do kill -TERM "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; done
  mic_pid= fez_pid=
}
trap stop EXIT
trap 'exit 130' INT TERM

echo "Recording into $out. Speak as you would while playing; if you stumble, r does the line again."
while IFS='|' read -r name words <&3; do  # (the lines come in on 3, so that Enter can come from the keyboard)
  again=r
  while [ "$again" = r ]; do
    printf '\n  %s\n\n' "$words"
    read -r -p "Enter to start " _
    pw-record --rate 48000 --channels 2 ${microphone:+--target "$microphone"} "$out/$name.mic.wav" & mic_pid=$!
    pw-record --rate 48000 --channels 2 -P '{ stream.capture.sink = true }' "$out/$name.fez.wav" & fez_pid=$!
    read -r -p "Recording: speak, then Enter to stop " _
    kill -0 "$mic_pid" && kill -0 "$fez_pid" || { echo "record.sh: a recording stopped by itself (see above)" >&2; exit 1; }
    stop
    read -r -p "Enter for the next line, r to do it again " again
  done
done 3< "$lines"
printf '\nDone: %s\n' "$out"
