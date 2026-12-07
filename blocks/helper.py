"""helper: hears what the player said and writes the block, for fez-xr --talk (src/talk.h has the whole picture).

fez-xr runs this program and talks to it over its standard input and output. Each message is a line with numbers in it,
then as many bytes as the line says:
  in    ask ID BLOCK N P M  N bytes of the block's text, P of the whole patch, as FEZ saves one, and M of sound (16 kHz,
                            one channel, 16 bit)
  out   heard ID N          the words
        block ID N M        what the new block does, in a sentence (N), and the block (M)
        error ID N          what went wrong, for the player to read (ID 0: not about one request)

Whisper turns the sound into words on this machine (whisper.cpp): the sound goes nowhere else, and its file is deleted as
soon as it has been heard. The words, the patch and FEZ's manual go to the model (blockwriter.py), which needs an API
key: ANTHROPIC_API_KEY, or a profile from `ant auth login`.

Each request has a thread of its own, so one that is slow and has been given up does not hold up the next.

What it needs, from the environment (the flake sets them all: `nix run .#talk`):
  WHISPER_MODEL   whisper.cpp's model file, ggml-base.en.bin      FEZ_MANUAL   FEZ's docs/manual.html
  FEZ_BLOCK       the block checker, if not build/fez-block       whisper-cli  on the PATH
"""

import os
import re
import subprocess
import sys
import tempfile
import threading
import time
import unicodedata
import wave

import anthropic

import blockwriter
from prompt import WHISPER_PROMPT

OUT = threading.Lock()
THREADS = str(min(8, os.cpu_count() or 4))     # whisper.cpp is no faster with more, and fez-xr needs some too


def ascii_only(text):
    """FEZ's font has the plain ASCII characters: a curly quote or a dash becomes the nearest one."""
    for a, b in (("‘", "'"), ("’", "'"), ("“", '"'), ("”", '"'), ("–", "-"), ("—", "-"), ("\t", "  ")):
        text = text.replace(a, b)
    return unicodedata.normalize("NFKD", text).encode("ascii", "ignore").decode()


def send(kind, number, *texts):
    parts = [ascii_only(t).encode() for t in texts]
    line = " ".join([kind, str(number)] + [str(len(p)) for p in parts]) + "\n"
    with OUT:                                  # a whole message at a time, whichever thread it is from
        sys.stdout.buffer.write(line.encode() + b"".join(parts))
        sys.stdout.buffer.flush()


def short(text, most=500):
    """One line, not too long for the headset."""
    text = " ".join(text.split())
    return text if len(text) <= most else text[:most - 3] + "..."


def hear(sound):
    """The words in the sound, or "" if there are none."""
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "said.wav")
        with wave.open(path, "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(16000)
            w.writeframes(sound)
        run = subprocess.run(["whisper-cli", "-m", os.environ["WHISPER_MODEL"], "-l", "en", "-nt", "-np", "-t", THREADS,
                              "--prompt", WHISPER_PROMPT, path], stdin=subprocess.DEVNULL, capture_output=True, text=True)
    if run.returncode != 0:
        raise RuntimeError("whisper-cli failed: " + run.stderr[-300:])
    return short(re.sub(r"\[[^]]*\]|\([^)]*\)|\*[^*]*\*", " ", run.stdout))     # (it writes [BLANK_AUDIO], (music) and the like)


def answer(client, manual, number, block, current, patch, sound):
    """One request, from the sound to a block or an error."""
    try:
        began = time.monotonic()
        words = hear(sound)
        if not re.search(r"\w", words):
            return send("error", number, "I did not hear any words.")
        send("heard", number, words)
        heard_in = time.monotonic() - began
        r = blockwriter.write_block(client, words, current, patch, block, manual=manual, clean=ascii_only)
        print(f"helper: heard in {heard_in:.1f} s, written in {r['seconds']:.1f} s, {r['attempts']} attempt(s)", file=sys.stderr)
        if r["source"] is None:
            send("error", number, short(r["summary"]) or "No block came back.")
        elif blockwriter.refusal_from_fez(r["check"]):
            send("error", number, short("No block that FEZ takes: " + blockwriter.refusal_from_fez(r["check"])))
        elif r["source"].strip() == current.strip():
            send("error", number, short(r["summary"]))             # nothing changed: the sentence says why
        else:
            send("block", number, short(r["summary"]), r["source"])
    except anthropic.AuthenticationError:
        send("error", number, "The API key was refused.")
    except anthropic.APIConnectionError:
        send("error", number, "No answer from the API: is the network up?")
    except anthropic.APIStatusError as e:
        print(f"helper: {e}", file=sys.stderr)
        send("error", number, f"The API said no ({e.status_code}): see the terminal.")
    except Exception as e:                                          # whatever it is, the player must not wait for ever
        print(f"helper: {type(e).__name__}: {e}", file=sys.stderr)
        no_key = "authentication method" in str(e)                   # (the SDK's complaint when it finds none)
        send("error", number, "No API key: set ANTHROPIC_API_KEY and start again." if no_key else "Something went wrong: see the terminal.")


def main():
    manual = blockwriter.manual_text(os.environ["FEZ_MANUAL"])
    client = anthropic.Anthropic(timeout=45, max_retries=1)
    read = sys.stdin.buffer
    while line := read.readline():
        _, number, block, n, p, m = line.split()
        current, patch = (read.read(int(size)).decode("ascii", "replace") for size in (n, p))
        sound = read.read(int(m))
        threading.Thread(target=answer, args=(client, manual, int(number), int(block), current, patch, sound), daemon=True).start()


if __name__ == "__main__":
    main()
