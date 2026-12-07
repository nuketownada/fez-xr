"""transcribe: how well does speech recognition hear a player while FEZ plays? Runs what `fez-xr --record` recorded through
whisper.cpp, on this machine, and compares the words with the lines that were read (see README.md, Recording speech).

Run inside `nix develop .#blocks`:

    python3 blocks/transcribe.py fez-speech/2026-12-06-215819 --models base.en,small.en

For each model and set it prints the word error rate: the words to change, add or take out to turn the transcript into
the line, out of the words in the line. Spelling that means the same is not counted ("3" for "three", "cut off" for
"cutoff"). --out FILE saves every transcript, as JSON, for eval.py --heard.

--louder DB asks how much louder FEZ could be. It takes the lines of the quiet set and adds FEZ as the microphone heard it
in the room (the ten seconds at the start of the rhythm and drone sets), turned up by DB decibels. It is a pretence: a
player would raise their voice, and real speakers and microphones distort when they are pushed.

The models are downloaded once, into build/whisper/, from whisper.cpp's own collection. Nothing recorded leaves this
machine.
"""

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import urllib.request
import wave

import numpy as np
from scipy.signal import resample_poly

HERE = os.path.dirname(os.path.abspath(__file__))
MODELS = os.path.join(HERE, "..", "build", "whisper")
MODEL_URL = "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-{}.bin"

# Whisper takes a prompt: text it should think came just before, which tips it toward that text's words and spelling.
# These are FEZ's words and a player's, in no line's order.
PROMPT = ("FEZ synthesiser. LFO, LZX, Lorenz, envelope, cutoff, drive, wavefolder, pulser, automaton, cells, gate, release, "
          "delay, pitch, C3, A4, semitone, octave, pentatonic, minor, random, accents, steps, route.")


def read_wav(path):
    """A 24-bit stereo WAV, as FEZ's recorder writes, as one channel of floats and its rate."""
    with wave.open(path) as w:
        raw = np.frombuffer(w.readframes(w.getnframes()), np.uint8).reshape(-1, 3).astype(np.int32)
        rate = w.getframerate()
    v = raw[:, 0] | raw[:, 1] << 8 | raw[:, 2] << 16
    v = np.where(v >= 1 << 23, v - (1 << 24), v) / float(1 << 23)          # 24-bit two's complement
    return v.reshape(-1, 2).mean(axis=1), rate


def write_wav16k(path, x, rate):
    """What Whisper listens to: 16 kHz, one channel, 16 bit."""
    y = resample_poly(x, 16000, rate)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(16000)
        w.writeframes((np.clip(y, -1, 1) * 32767).astype("<i2").tobytes())


def read_lines(path):
    """lines.tsv: {name: (start, end, words)} in mic.wav. A line read twice has two rows, and the last one counts."""
    rows = [r.rstrip("\n").split("\t") for r in open(path)][1:]
    return {r[0]: (int(r[1]), int(r[2]), r[5]) for r in rows}


NUMBERS = dict(zero="0", one="1", two="2", three="3", four="4", five="5", six="6", seven="7", eight="8", nine="9", ten="10")


def words_of(text):
    """The words that matter for comparing: lower case, no punctuation, one spelling for things spelt two ways."""
    t = re.sub(r"[^a-z0-9# ]", " ", text.lower().replace("'", ""))
    t = re.sub(r"\bl f o\b", "lfo", re.sub(r"\bcut off\b", "cutoff", re.sub(r"\bhalf way\b", "halfway", t)))
    t = " ".join(NUMBERS.get(w, w) for w in t.split())
    t = re.sub(r"\b4th\b", "fourth", re.sub(r"\b([a-g]) (\d)\b", r"\1\2", t))                # "C 3" is C3
    return t.split()


def errors(said, heard):
    """The fewest words changed, added and taken out to turn one list of words into the other."""
    row = list(range(len(heard) + 1))
    for i, a in enumerate(said, 1):
        last, row[0] = row[0], i
        for j, b in enumerate(heard, 1):
            last, row[j] = row[j], min(row[j] + 1, row[j - 1] + 1, last + (a != b))
    return row[-1]


def model_file(name):
    path = os.path.join(MODELS, f"ggml-{name}.bin")
    if not os.path.exists(path):
        os.makedirs(MODELS, exist_ok=True)
        print(f"downloading {name} ...", file=sys.stderr)
        urllib.request.urlretrieve(MODEL_URL.format(name), path + ".part")
        os.rename(path + ".part", path)
    return path


def transcribe(model, clips, prompt):
    """Run whisper.cpp over {name: wav path}. Returns {name: text} and the seconds a clip, the model's loading shared out."""
    args = ["whisper-cli", "-m", model_file(model), "-l", "en", "-nt", "-otxt", "-np"]
    if prompt:
        args += ["--prompt", prompt]
    began = time.monotonic()
    run = subprocess.run(args + list(clips.values()), capture_output=True, text=True)
    if run.returncode != 0:
        sys.exit("whisper-cli failed:\n" + run.stderr[-2000:])
    seconds = (time.monotonic() - began) / len(clips)
    return {n: " ".join(open(p + ".txt").read().split()) for n, p in clips.items()}, seconds


def mixed_with_room(sound, lines, room, db):
    """The quiet set's sound with a set's room (FEZ alone, at the microphone) added under each line, turned up by db."""
    out = sound.copy()
    for start, end, _ in lines.values():
        out[start:end] += np.resize(room, end - start) * 10 ** (db / 20)
    return np.clip(out, -1, 1)


def main():
    ap = argparse.ArgumentParser(description="Score speech recognition on what fez-xr --record recorded.")
    ap.add_argument("dir", help="a recording: the directory with quiet/, rhythm/ and drone/ in it")
    ap.add_argument("--models", default="base.en,small.en")
    ap.add_argument("--no-prompt", action="store_true", help="do not tell Whisper FEZ's words first")
    ap.add_argument("--mic", default="mic.wav", help="the file in each set to listen to")
    ap.add_argument("--louder", type=float, metavar="DB", help="the quiet set with FEZ added, this much louder than it was")
    ap.add_argument("--out", help="save every transcript here, as JSON")
    a = ap.parse_args()
    sets = [s for s in ("quiet", "rhythm", "drone") if os.path.exists(os.path.join(a.dir, s, a.mic))]
    heard = {}
    with tempfile.TemporaryDirectory() as tmp:
        for s in sets:
            sound, rate = read_wav(os.path.join(a.dir, s, a.mic))
            lines = read_lines(os.path.join(a.dir, s, "lines.tsv"))
            if a.louder is not None:
                if s == "quiet":
                    continue
                room = sound[rate:9 * rate]                      # FEZ, nobody talking (the set begins with ten seconds of it)
                sound, _ = read_wav(os.path.join(a.dir, "quiet", a.mic))
                lines = read_lines(os.path.join(a.dir, "quiet", "lines.tsv"))
                sound = mixed_with_room(sound, lines, room, a.louder)
            clips = {}
            for name, (start, end, _) in lines.items():
                clips[name] = os.path.join(tmp, f"{s}-{name}.wav")
                write_wav16k(clips[name], sound[start:end], rate)
            for model in a.models.split(","):
                texts, seconds = transcribe(model, clips, "" if a.no_prompt else PROMPT)
                wrong = total = right = 0
                misses = []
                for name, (_, _, said) in lines.items():
                    e = errors(words_of(said), words_of(texts[name]))
                    wrong, total, right = wrong + e, total + len(words_of(said)), right + (e == 0)
                    if e:
                        misses.append(f"    {e}  {name}: {texts[name]}")
                    heard.setdefault(model, {}).setdefault(s, {})[name] = texts[name]
                print(f"{model:16} {s:7} word errors {100 * wrong / total:5.1f}%   {right} of {len(lines)} lines perfect   "
                      f"{seconds:.2f} s a line", *misses, sep="\n", flush=True)
    if a.out:
        with open(a.out, "w") as f:
            json.dump(heard, f, indent=1)


if __name__ == "__main__":
    main()
