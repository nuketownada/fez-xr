"""The helper's tests: the messages, and what it says when things go wrong. Whisper and the model are pretend; FEZ's checker
is the real one. `nix flake check` runs it, or `python3 blocks/test_helper.py` in `nix develop .#blocks` after `make blocks`."""

import io
import os
import sys
from types import SimpleNamespace as Obj

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import helper  # noqa: E402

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


PATCH = "FEZ PATCH 5\npulser 0 on 1 rate 120\nreg BP3 1\nreg BP5 1\nblock 3\n> C4 PITCH !\n> 1 GATE !\nblock 5\n> S0 @ 1 + 16 MOD S0 !\n"


def messages(words, model, current="C4 PITCH !\n1 GATE !\n", patch=PATCH):
    """Answer one request, and take the messages it sent apart as fez-xr does: a list of (kind, number, text ...)."""
    out, real = io.BytesIO(), sys.stdout
    helper.hear = lambda sound: words
    sys.stdout = Obj(buffer=out)
    try:
        helper.answer(model, "the manual", 7, 3, current, patch, b"")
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


GOOD = "Plays C3 — lower.\n```\n\\ an octave’s drop\nC3 PITCH !\n1 GATE !\n```"

m = messages("an octave lower", Model(GOOD))
check([x[:2] for x in m] == [("heard", 7), ("block", 7)], "the words, then the block")
check(m[-1][2:] == ("Plays C3 - lower.", "\\ an octave's drop\nC3 PITCH !\n1 GATE !\n"), "in characters FEZ's font has")

model = Model("Oops.\n```\n1 FOO !\n```", GOOD)
m = messages("an octave lower", model)
check(m[-1][0] == "block" and len(model.asked) == 2 and "FOO" in model.asked[1][-1]["content"], "FEZ's complaint goes back, once")

m = messages("x", Model("Oops.\n```\n1 FOO !\n```", "Oops.\n```\n1 BAR !\n```"))
check(m[-1][0] == "error" and "BAR" in m[-1][2], "still wrong: an error, not a block")

m = messages("x", Model("Long.\n```\n" + "\\ " + "x" * 1300 + "\n```", GOOD))
check(m[-1][0] == "block" and len(m[-1][3]) < 1280, "a block with too much text is sent back")

m = messages("sing", Model("FEZ cannot sing.\n```\nC4 PITCH !\n1 GATE !\n```"))
check(m[-1] == ("error", 7, "FEZ cannot sing."), "a block that did not change: the sentence says why")

model = Model(GOOD)
messages("an octave lower", model)
said = model.asked[0][0]["content"]
check("S0 @ 1 + 16 MOD S0 !" in said and "block 3" in said, "the model is given the whole patch, and which block to write")
check(messages("x", Model(GOOD), patch="")[-1][0] == "block", "no patch came: the block alone will do")

# the checker plays the patch round the block: a counter in another block counts, once for each run here
r = helper.blockwriter.check("S0 @ P0 !\n", PATCH, 3)
seen = [run["P0"] for run in r["trace"]]
check(all((b - a) % 16 == 1 for a, b in zip(seen, seen[1:])), "another block's counter goes up as the block runs")
check(list(r["writes"]) == ["P0"], "and only the block's own writes are reported")

class Busy(Model):
    """A pretend client whose fast mode is at its limit."""
    def create(self, **request):
        if "speed" in request:
            reply = helper.anthropic.RateLimitError.__new__(helper.anthropic.RateLimitError)
            raise reply
        return super().create(**request)


check(messages("an octave lower", Busy(GOOD))[-1][0] == "block", "the fast mode is at its limit: the usual speed")

check(messages("...", Model())[-1][0] == "error", "no words: an error, and the model is not asked")
check(messages("x", Model())[-1][0] == "error", "anything that breaks: an error, so nobody waits for ever")

print(f"{fails} helper test(s) failed" if fails else "helper tests ok")
sys.exit(1 if fails else 0)
