"""The helper's tests: the messages, and what it says when things go wrong. Whisper and the model are pretend; FEZ's checker
is the real one. `nix flake check` runs it, or `python3 blocks/test_helper.py` in `nix develop .#blocks` after `make blocks`."""

import io
import json
import os
import sys
from types import SimpleNamespace as Obj

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import helper  # noqa: E402

HEAR = helper.hear                              # the real one: messages() below puts a pretend one in its place

fails = 0


def check(ok, what):
    global fails
    if not ok:
        fails += 1
        print("FAIL:", what)


class Model:
    """A pretend client: answers each request with the next of its answers, and keeps what it was asked."""
    def __init__(self, *answers):
        self.answers, self.asked, self.messages = list(answers), [], self

    def create(self, **request):
        self.asked.append(list(request["messages"]))
        usage = Obj(input_tokens=1, output_tokens=1, cache_creation_input_tokens=0, cache_read_input_tokens=0)
        return Obj(stop_reason="end_turn", usage=usage, content=[Obj(type="text", text=self.answers.pop(0))])


PATCH = helper.patchwriter.PATCH_HEADER + "\npulser 0 on 1 rate 120\nreg BP3 1\nreg BP5 1\nblock 3\n> C4 PITCH !\n> 1 GATE !\nblock 5\n> S0 @ 1 + 16 MOD S0 !\n"


def messages(words, model, pending="", history=""):
    """Answer one request, and take the messages it sent apart as fez-xr does: a list of (kind, number, text ...)."""
    out, real = io.BytesIO(), sys.stdout
    helper.hear = lambda sound: words
    sys.stdout = Obj(buffer=out)
    try:
        helper.answer(model, "the manual", 7, 3, PATCH, pending, b"", history)
    finally:
        sys.stdout = real
    data, found = out.getvalue(), []
    while data:
        line, data = data.split(b"\n", 1)
        kind, number, *sizes = line.decode().split()
        texts = []
        for n in map(int, sizes):
            texts.append(data[:n].decode())
            data = data[n:]
        found.append((kind, int(number), *texts))
    return found


GOOD = "Plays C3 — lower.\n```\nreg CUTOFF 9000\nblock 3\n> \\ an octave’s drop\n> C3 PITCH !\n> 1 GATE !\n```"
WRONG = "Oops.\n```\nblock 3\n> 1 %s !\n```"

m = messages("an octave lower", Model(GOOD))
check([x[:2] for x in m] == [("heard", 7), ("changes", 7)], "the words, then the changes")
check(m[-1][2:] == ("Plays C3 - lower.", "reg CUTOFF 9000\nblock 3\n> \\ an octave's drop\n> C3 PITCH !\n> 1 GATE !\n"), "in characters FEZ's font has")

model = Model(WRONG % "FOO", GOOD)
m = messages("an octave lower", model)
check(m[-1][0] == "changes" and len(model.asked) == 2 and "FOO" in model.asked[1][-1]["content"], "FEZ's complaint goes back, once")

m = messages("x", Model(WRONG % "FOO", WRONG % "BAR"))
check(m[-1][0] == "error" and "BAR" in m[-1][2], "still wrong: an error, not changes")

model = Model("Oops.\n```\nblock 3\n> DROP\n```", GOOD)
messages("x", model)
check(len(model.asked) == 2 and "block 3 faulted" in model.asked[1][-1]["content"], "a block that faults when it runs is sent back")

m = messages("sing", Model("FEZ cannot sing.\n```\n```"))
check(m[-1] == ("error", 7, "FEZ cannot sing."), "nothing to change: the sentence says why")

model = Model(GOOD)
messages("an octave lower", model, pending="reg FOLD 77\n")
said = model.asked[0][0]["content"]
check("S0 @ 1 + 16 MOD S0 !" in said and "block 3 chosen" in said and "reg FOLD 77" in said, "the model has the patch, the choice, and what is on show")
model = Model(GOOD)
messages("an octave lower", model)
check("already offered" not in model.asked[0][0]["content"], "with nothing on show, nothing is said of it")
check("<history>" not in model.asked[0][0]["content"], "with no history, nothing is said of it")
check(model.asked[0][0]["content"] == helper.patchwriter.request_text("an octave lower", PATCH, 3), "the request as request_text words it")
check(helper.patchwriter.system_text("") == helper.patchwriter.INSTRUCTIONS and "<manual>\nthe manual\n</manual>" in
      helper.patchwriter.system_text("the manual"), "with no manual, the instructions alone; with one, the manual after them")
r = helper.patchwriter.write_changes(Model(GOOD), "an octave lower", PATCH, 3, manual="the manual", model="another", options={})
check(r["answer"] == GOOD, "the answer as the model wrote it comes back too")
model = Model(GOOD)
messages("no, from the notes it had", model, history='They said "lead from the density". You offered: Picks. They said yes.\n')
check('"lead from the density"' in model.asked[0][0]["content"].split("<patch>")[0], "the history goes to the model, before the patch")

# dropped: before the model is asked, it is not asked; after, its answer is not sent, and FEZ's complaint does not go back
model = Model(GOOD)
helper.DROPPED.add(7)
check(messages("an octave lower", model) == [] and model.asked == [], "dropped before the model: not asked, and nothing said")
helper.DROPPED.clear()
model = Model(WRONG % "FOO", GOOD)
real_create = model.create
def create_then_drop(**request):
    helper.DROPPED.add(7)                       # the player taps while the model is at work
    return real_create(**request)
model.create = create_then_drop
check(messages("x", model) == [("heard", 7, "x")] and len(model.asked) == 1, "dropped while the model works: no second try, no answer")
helper.DROPPED.clear()

# the checker plays the whole patch: another block's counter counts as the changed block runs, and a fault is found in a
# block that nothing runs
r = helper.patchwriter.play(PATCH, "block 3\n> S0 @ S1 !\n")
seen = [step["regs"].get("S1") for step in r["steps"]]
check(seen[1:6] == [1, 2, 3, 4, 5], "another block's counter goes up as the block runs")
check(helper.patchwriter.play(PATCH, "block 9\n> DROP\n")["faults"][0][0] == 9, "a block no pulser runs is tried too")
example = json.loads(helper.subprocess.run([helper.patchwriter.CHECKER, "--seconds", "1", "--example", "1"], capture_output=True,
                                           text=True).stdout)
check(example["ok"] and example["patch"].startswith(helper.patchwriter.PATCH_HEADER + "\nname "), "fez-play --example: FEZ's own patch")


class Busy(Model):
    """A pretend client whose fast mode is at its limit."""
    def create(self, **request):
        if "speed" in request:
            reply = helper.anthropic.RateLimitError.__new__(helper.anthropic.RateLimitError)
            raise reply
        return super().create(**request)


check(messages("an octave lower", Busy(GOOD))[-1][0] == "changes", "the fast mode is at its limit: the usual speed")


# A service that is busy (429) is asked again after the wait it asks for, and the time kept is only the request that answered.
import httpx2  # noqa: E402  (the HTTP library the SDK is built on)


def busy_reply(wait):
    response = httpx2.Response(429, headers={"retry-after": wait}, request=httpx2.Request("POST", "https://example.invalid"))
    return helper.anthropic.RateLimitError("busy", response=response, body=None)


class BusyFirst(Model):
    """A pretend client that is busy the first `n` times."""
    def __init__(self, n, *answers):
        super().__init__(*answers)
        self.busy = n

    def create(self, **request):
        if self.busy:
            self.busy -= 1
            raise busy_reply("0.2")
        return super().create(**request)


asked = dict(model="m", max_tokens=1, system="", messages=[])
reply, seconds, failed, lost, _ = helper.patchwriter.ask_model(BusyFirst(2, GOOD), asked, {}, 3, lambda: False)
check(failed == 2 and lost >= 0.4 and seconds < 0.1, "busy twice: asked again after the waits, which the time leaves out")
for tries, dropped, what in ((1, lambda: False, "busy more often than it may be asked: the error"),
                             (5, lambda: True, "dropped while it waits: not asked again")):
    try:
        helper.patchwriter.ask_model(BusyFirst(2, GOOD), asked, {}, tries, dropped)
        check(False, what)
    except helper.anthropic.RateLimitError:
        pass
r = helper.patchwriter.write_changes(BusyFirst(1, GOOD), "an octave lower", PATCH, 3, manual="the manual", busy_tries=2,
                                     model="another", options={})     # (the default model's fast mode would fall back instead)
check(r["changes"] and r["calls"][0]["failed"] == 1 and r["waited"] >= 0.2 and r["seconds"] < r["waited"],
      "write_changes: the answer, how many tries failed, and its time without the wait")

check(messages("...", Model())[-1][0] == "error", "no words: an error, and the model is not asked")
check(messages("x", Model())[-1][0] == "error", "anything that breaks: an error, so nobody waits for ever")

# whisper-server, pretend: a small web server that checks the sound is a WAV file in the form whisper.cpp takes (16 kHz,
# one channel, 16 bit), and answers with words as the real one does, between the markers it writes for silence.
PRETEND_SERVER = """#!%s
import io, sys, wave
from http.server import BaseHTTPRequestHandler, HTTPServer
args = sys.argv[1:]
if "-m" not in args: sys.exit("no model given")
class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def reply(self, text):
        self.send_response(200); self.end_headers(); self.wfile.write(text.encode())
    def do_GET(self): self.reply("whisper")
    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"]))
        with wave.open(io.BytesIO(body[body.index(b"RIFF"):])) as w:
            form = (w.getframerate(), w.getnchannels(), w.getsampwidth(), w.getnframes())
        self.reply("[BLANK_AUDIO] make it darker %%d %%d %%d %%d\\n" %% form if self.path == "/inference" else "?")
HTTPServer(("127.0.0.1", int(args[args.index("--port") + 1])), Handler).serve_forever()
""" % sys.executable

with helper.tempfile.TemporaryDirectory() as tmp:
    server, broken = os.path.join(tmp, "whisper-server"), os.path.join(tmp, "broken")
    with open(server, "w") as f:
        f.write(PRETEND_SERVER)
    with open(broken, "w") as f:
        f.write(f"#!{sys.executable}\nimport sys\nsys.exit('cannot load the model')\n")
    os.chmod(server, 0o755)
    os.chmod(broken, 0o755)
    helper.start_whisper(server, model="pretend.bin")
    check(HEAR(bytes(32000)) == "make it darker 16000 1 2 16000", "the sound goes to the server as a WAV file, and the words come back")
    process = helper.WHISPER["process"]
    helper.stop_whisper()
    check(process.poll() is not None and not helper.WHISPER, "stop_whisper stops it")
    try:
        helper.start_whisper(broken, model="pretend.bin")
        check(False, "a server that does not start: an error")
    except RuntimeError as e:
        check("cannot load the model" in str(e), "a server that does not start: its own words say why")
    # fez-xr ends the helper with SIGKILL: the server must not outlive it
    child = helper.subprocess.run([sys.executable, "-c", f"""
import os, sys, signal
sys.path.insert(0, {os.path.dirname(os.path.abspath(__file__))!r})
import helper
helper.start_whisper({server!r}, model="pretend.bin")
print(helper.WHISPER["process"].pid, flush=True)
os.kill(os.getpid(), signal.SIGKILL)
"""], capture_output=True, text=True)
    pid = int(child.stdout.split()[0])
    for _ in range(100):                                         # (Linux stops it at once; give it a second at most)
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            break
        helper.time.sleep(0.01)
    else:
        os.kill(pid, 9)
        check(False, "a helper killed outright takes its whisper-server with it")

print(f"{fails} helper test(s) failed" if fails else "helper tests ok")
sys.exit(1 if fails else 0)
