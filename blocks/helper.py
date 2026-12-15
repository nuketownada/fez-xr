"""helper: hears what the player said and writes the changes to the patch, for fez-xr --talk (src/talk.h has the whole picture).

fez-xr runs this program and talks to it over its standard input and output. Each message is a line with numbers in it,
then as many bytes as the line says:
  in    ask ID BLOCK P C H M  BLOCK is the one the player has chosen. P bytes of the whole patch, as FEZ saves one, C of
                            the changes on show that the player is talking about (0: none), H of the history (what
                            became of the last requests, in words), and M of sound (16 kHz, one channel, 16 bit)
        drop ID             the player has given that one up: it is not sent to the model if it has not gone yet, not
                            tried again, and not answered
  out   heard ID N          the words
        changes ID N M      what the changes do, in a sentence (N), and the changes (M), as src/changes.h has them
        error ID N          what went wrong, for the player to read (ID 0: not about one request)

Whisper turns the sound into words on this machine (whisper.cpp): the sound goes nowhere else, and is never written to a
file. The words, the patch and FEZ's manual go to the model (patchwriter.py), which needs an API key: ANTHROPIC_API_KEY,
or a profile from `ant auth login`.

whisper.cpp runs as a server (whisper-server) for as long as the helper does, so the model is loaded once, not for every
request: on a graphics card that is most of the time it took (0.5 s a request with whisper-cli, 0.05 s with the server;
blocks/README.md). It listens on 127.0.0.1 only, on a port nothing else is using, and each sound goes to it over HTTP.

Each request has a thread of its own, so one that is slow and has been given up does not hold up the next. A request the
model is already working on when it is dropped is left to finish (the API has no way to stop it), and its answer thrown away.

What it needs, from the environment (the flake sets them all: `nix run .#talk`):
  WHISPER_MODEL   whisper.cpp's model file, ggml-base.en.bin      FEZ_MANUAL      FEZ's docs/manual.html
  FEZ_PLAY        what tries the changes, if not build/fez-play   whisper-server  on the PATH
"""

import ctypes
import io
import os
import re
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unicodedata
import urllib.request
import uuid
import wave

import anthropic

import patchwriter
from prompt import WHISPER_PROMPT

OUT = threading.Lock()
DROPPED = set()                                # the numbers of the requests the player has given up
THREADS = str(min(8, os.cpu_count() or 4))     # whisper.cpp is no faster with more, and fez-xr needs some too
WHISPER = {}                                   # the running whisper-server: its "process" and its "url" (start_whisper)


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


def free_port():
    """A port on 127.0.0.1 that nothing is listening on: the system picks one for a socket that is closed straight away.
    (Something else could take it in the moment before whisper-server does; then start_whisper says it did not start.)"""
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def die_with_parent():
    """Run in whisper-server's process just before it starts: Linux is to stop it (SIGTERM) when the helper ends, however
    the helper ends. fez-xr ends the helper with SIGKILL (talk_free), which leaves the helper no chance to stop it, and a
    server left running would keep the model in the graphics card's memory. 1 is PR_SET_PDEATHSIG, from <linux/prctl.h>."""
    ctypes.CDLL(None).prctl(1, signal.SIGTERM)


def start_whisper(command="whisper-server", model=None, wait=60):
    """Start whisper.cpp's server with the model loaded, and wait until it answers. Its own messages go to a file with no
    name (deleted as it is closed); they hold no words, and are shown only if it does not start."""
    port = free_port()
    log = tempfile.TemporaryFile()
    process = subprocess.Popen([command, "-m", model or os.environ["WHISPER_MODEL"], "-l", "en", "-nt", "-t", THREADS,
                                "--prompt", WHISPER_PROMPT, "--host", "127.0.0.1", "--port", str(port)],
                               stdin=subprocess.DEVNULL, stdout=log, stderr=log, preexec_fn=die_with_parent)
    url = f"http://127.0.0.1:{port}"
    began = time.monotonic()
    while time.monotonic() - began < wait:
        if process.poll() is not None:
            break
        try:
            urllib.request.urlopen(url + "/", timeout=1).close()      # its page: it answers once the model is loaded
            WHISPER.update(process=process, url=url)
            return url
        except OSError:
            time.sleep(0.05)
    process.kill()
    process.wait()
    log.seek(0)
    raise RuntimeError(f"{command} did not start: " + log.read()[-500:].decode("utf-8", "replace"))


def stop_whisper():
    if WHISPER:
        WHISPER["process"].terminate()
        WHISPER["process"].wait()
        WHISPER.clear()


def hear(sound):
    """The words in the sound, or "" if there are none. The sound goes to whisper-server as a WAV file, in memory, in the
    form a web page's file upload takes (multipart/form-data): a boundary line, a few headers, the bytes."""
    wav = io.BytesIO()
    with wave.open(wav, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(16000)
        w.writeframes(sound)
    boundary = uuid.uuid4().hex
    body = (f"--{boundary}\r\nContent-Disposition: form-data; name=\"response_format\"\r\n\r\ntext\r\n"
            f"--{boundary}\r\nContent-Disposition: form-data; name=\"file\"; filename=\"said.wav\"\r\n"
            f"Content-Type: audio/wav\r\n\r\n").encode() + wav.getvalue() + f"\r\n--{boundary}--\r\n".encode()
    request = urllib.request.Request(WHISPER["url"] + "/inference", data=body,
                                     headers={"Content-Type": "multipart/form-data; boundary=" + boundary})
    with urllib.request.urlopen(request, timeout=60) as reply:
        words = reply.read().decode("utf-8", "replace")
    return short(re.sub(r"\[[^]]*\]|\([^)]*\)|\*[^*]*\*", " ", words))     # (it writes [BLANK_AUDIO], (music) and the like)


def answer(client, manual, number, chosen, patch, pending, sound, history=""):
    """One request, from the sound to changes or an error. Nothing is sent once it has been dropped."""
    def tell(*message):
        if number not in DROPPED:
            send(*message)
    try:
        began = time.monotonic()
        words = hear(sound)
        if number in DROPPED:
            print("helper: dropped before the model was asked", file=sys.stderr)
            return
        if not re.search(r"\w", words):
            return tell("error", number, "I did not hear any words.")
        tell("heard", number, words)
        heard_in = time.monotonic() - began
        r = patchwriter.write_changes(client, words, patch, chosen, pending, manual=manual, clean=ascii_only, history=history,
                                     dropped=lambda: number in DROPPED)
        print(f"helper: heard in {heard_in:.1f} s, written in {r['seconds']:.1f} s, {r['attempts']} attempt(s)", file=sys.stderr)
        problem = r["played"] and patchwriter.refusal_from_fez(r["played"])
        if problem:
            tell("error", number, short("No changes that FEZ takes: " + problem))
        elif not r["changes"]:
            tell("error", number, short(r["summary"]) or "No changes came back.")       # the sentence says why
        else:
            tell("changes", number, short(r["summary"]), r["changes"])
    except anthropic.AuthenticationError:
        tell("error", number, "The API key was refused.")
    except anthropic.APIConnectionError:
        tell("error", number, "No answer from the API: is the network up?")
    except anthropic.APIStatusError as e:
        print(f"helper: {e}", file=sys.stderr)
        tell("error", number, f"The API said no ({e.status_code}): see the terminal.")
    except Exception as e:                                          # whatever it is, the player must not wait for ever
        print(f"helper: {type(e).__name__}: {e}", file=sys.stderr)
        no_key = "authentication method" in str(e)                   # (the SDK's complaint when it finds none)
        tell("error", number, "No API key: set ANTHROPIC_API_KEY and start again." if no_key else "Something went wrong: see the terminal.")


def main():
    manual = patchwriter.manual_text(os.environ["FEZ_MANUAL"])
    client = anthropic.Anthropic(timeout=45, max_retries=0)      # (patchwriter.ask_model tries again itself: once, as before)
    try:
        start_whisper()
    except Exception as e:
        print(f"helper: {e}", file=sys.stderr)
        send("error", 0, "Whisper did not start: see the terminal.")
        return
    try:
        serve(client, manual)
    finally:
        stop_whisper()


def serve(client, manual):
    """Read fez-xr's messages until it closes the pipe: each request is answered in a thread of its own."""
    read = sys.stdin.buffer
    while line := read.readline():
        kind, number, *sizes = line.split()
        if kind == b"drop":
            DROPPED.add(int(number))
            continue
        chosen, p, c, h, m = sizes
        patch, pending, history = (read.read(int(size)).decode("ascii", "replace") for size in (p, c, h))
        sound = read.read(int(m))
        threading.Thread(target=answer, args=(client, manual, int(number), int(chosen), patch, pending, sound, history), daemon=True).start()


if __name__ == "__main__":
    main()
