"""blockwriter: turn what a player asks for, in plain words, into a block of FEZ code.

This is the experiment in writing blocks by voice (see README.md here). In the headset, speech recognition running on
this machine will turn what the player says into text. Here the text is typed, so the part that has to work first can
be tried on its own: can a small, cheap model write FEZ blocks well?

How one request goes:
  1) The model is given FEZ's whole manual (the language, every word, every register), the block as it is now, and
     what the player asked for. It answers with one line saying what it did, and the complete new block.
  2) The block is checked with FEZ itself: build/fez-block compiles it with FEZ's compiler and runs it on a quiet
     synth (see fez_block.c). The model can be wrong; FEZ cannot.
  3) If FEZ refuses it (it does not compile, or it faults when it runs), FEZ's own error goes back to the model, and it
     tries again, up to `retries` times.
Nothing here plays the block: in the headset the player will see it and say yes first.

Run inside `nix develop .#blocks` (which supplies the SDK and FEZ's manual), after `make blocks`:

    python3 blocks/blockwriter.py "play a random note from C minor every time" [--block FILE] [--model MODEL]

The API key comes from the environment as the SDK finds it: ANTHROPIC_API_KEY, or a profile from `ant auth login`.
"""

import argparse
import html
import json
import os
import re
import subprocess
import sys
import time

import anthropic

HERE = os.path.dirname(os.path.abspath(__file__))
CHECKER = os.environ.get("FEZ_BLOCK") or os.path.join(HERE, "..", "build", "fez-block")
BLOCK_CHARS = 1278        # the most text FEZ's editor lets a block have (BLOCK_SRC_MAX, less its ends)

# Haiku first: it is the cheapest, and if it writes good blocks nothing bigger is needed. Sonnet is the step up.
DEFAULT_MODEL = "claude-haiku-5-5"
# How hard it thinks before it answers: low, medium, high ... More is slower.
DEFAULT_EFFORT = "medium"

# What the model is told about its job. FEZ's manual follows it (see system_prompt), so this part only has to say what
# is special about writing a block for someone in a headset.
INSTRUCTIONS = """\
You write code for FEZ, a small synthesiser programmed in a Forth-like language. Its whole manual is below: the \
language, every word and every register. Write only what the manual allows; FEZ has nothing else.

A player is wearing a VR headset, playing FEZ. They say what they want one block of code to do, and you write the \
block. Their words come from speech recognition, so a name may be misheard (\"cut off\" for CUTOFF, \"dry of\" for \
DRIVE, \"L F O\" for LFO): read them as a musician would mean them. They describe what they want to hear, not code.

Rules for the block:
- Answer with the complete new block, not a change to it: what you write replaces the block.
- Keep what the block already does unless they ask to change it, and keep its comments where they still hold.
- A block holds at most 128 tokens (slots). There are no negative numbers to type: write 5 NEG for -5.
- Begin with a short comment line saying what the block does, as FEZ's own examples do.
- The block runs each time its pulser fires. Do not try to set pulser rates or which block a pulser runs unless asked.

Answer in exactly this form, and nothing else: one plain sentence saying what you did, for the player to read, then \
the block in a fenced code block:

Plays a random note of C minor pentatonic over two octaves, every time.
```
\\ random note, C minor pentatonic, C3 to C5
...
```
If FEZ cannot do what they ask, say so in the sentence and return the block unchanged."""


def manual_text(path):
    """FEZ's manual as plain text: the HTML taken off, tables kept as lines. The chapter on the handheld (the buttons
    of a games console) is left out: it is about another way of playing, not the language."""
    page = open(path, encoding="utf-8").read()
    page = re.sub(r"(?s)<(script|style)[^>]*>.*?</\1>", "", page)
    start, end = page.find('id="handheld-h"'), page.find('id="patches-h"')
    if 0 <= start < end:
        page = page[:page.rfind("<", 0, start)] + page[page.rfind("<", 0, end):]
    page = re.sub(r"</t[dh]>", "  ", page)                                   # a table's cells, apart
    # The word reference's names and stack pictures, apart from what follows them. Only those spans: every token of the
    # manual's code is in a span too (for its colour), and the code must keep its own spacing, since a model copies it.
    page = re.sub(r'(<span class="(?:name|stack)">[^<]*)</span>', r"\1  ", page)
    page = re.sub(r"<br\s*/?>|</(p|tr|li|h[1-6]|div|pre)>", "\n", page)      # its rows and paragraphs, a line each
    text = html.unescape(re.sub(r"<[^>]+>", "", page))
    return re.sub(r"\n\s*\n+", "\n\n", text).strip()


def system_prompt(manual):
    """The instructions and the manual, marked for caching: they are the same for every request, so after the first
    the API reads them from its cache at a tenth of the price."""
    return [{"type": "text", "text": INSTRUCTIONS + "\n\n<manual>\n" + manual + "\n</manual>",
             "cache_control": {"type": "ephemeral"}}]


def check(source, setup=None, runs=64):
    """Ask FEZ: build/fez-block compiles the block and runs it (see fez_block.c). Returns its answer as a dict."""
    if len(source) > BLOCK_CHARS:
        return {"ok": False, "error": f"the text is {len(source)} characters, and a block has room for {BLOCK_CHARS}", "token": "", "pos": -1}
    args = [CHECKER, "--runs", str(runs)]
    tmp = None
    if setup:
        tmp = os.path.join(os.environ.get("TMPDIR", "/tmp"), f"fez-setup-{os.getpid()}.fez")
        with open(tmp, "w") as f:
            f.write(setup)
        args += ["--setup", tmp]
    try:
        out = subprocess.run(args + ["-"], input=source, capture_output=True, text=True, check=True).stdout
    finally:
        if tmp:
            os.remove(tmp)
    return json.loads(out)


def refusal_from_fez(result):
    """FEZ's complaint about a block, in a sentence, or None if it has none."""
    if not result["ok"]:
        where = f" (at the token {result['token']!r})" if result["token"] else ""
        return f"FEZ would not compile it: {result['error']}{where}."
    if result["fault"]:
        return f"It compiled, but faulted when it ran: {result['fault']}."
    return None


def parse_answer(text):
    """The model's sentence and block, from its answer. The block is the first fenced code block."""
    m = re.search(r"```[A-Za-z]*\n(.*?)```", text, re.S)
    if not m:
        return text.strip(), None
    return text[:m.start()].strip(), m.group(1).rstrip() + "\n"


def write_block(client, request, current="", setup=None, model=DEFAULT_MODEL, retries=1, manual=None, effort=DEFAULT_EFFORT,
                clean=lambda text: text):
    """One request, as described at the top. Returns a dict: the summary and source of the last attempt, FEZ's check
    of it, how many attempts it took, the tokens used and how long it took. `clean` is done to the block before FEZ checks it."""
    manual = manual or manual_text(os.environ["FEZ_MANUAL"])
    context = f"The block now:\n```\n{current.strip() or '(empty)'}\n```\n"
    if setup:
        context += f"\nThe patch's setup block, which runs once when the patch loads:\n```\n{setup.strip()}\n```\n"
    messages = [{"role": "user", "content": context + f"\nThe player said: \"{request}\""}]
    usage = {"input": 0, "cache_write": 0, "cache_read": 0, "output": 0}
    began = time.monotonic()
    summary, source, result = "", None, None
    for attempt in range(1, retries + 2):
        response = client.messages.create(model=model, max_tokens=16000, system=system_prompt(manual), messages=messages,
                                          output_config={"effort": effort})
        u = response.usage
        usage["input"] += u.input_tokens
        usage["cache_write"] += u.cache_creation_input_tokens or 0
        usage["cache_read"] += u.cache_read_input_tokens or 0
        usage["output"] += u.output_tokens
        if response.stop_reason == "refusal":
            return {"summary": "(the model declined)", "source": None, "check": None, "attempts": attempt,
                    "usage": usage, "seconds": time.monotonic() - began}
        text = "".join(b.text for b in response.content if b.type == "text")
        summary, source = parse_answer(text)
        if source is None:
            complaint = "There was no fenced code block in your answer. Answer in the form asked for."
            result = None
        else:
            source = clean(source)
            result = check(source, setup)
            complaint = refusal_from_fez(result)
        if complaint is None or attempt > retries:
            break
        # 3) FEZ's own words go back, and the model tries again. (The whole answer is passed back unchanged, as the
        #    API expects a conversation to be.)
        messages.append({"role": "assistant", "content": response.content})
        messages.append({"role": "user", "content": complaint + " Write the block again."})
    return {"summary": summary, "source": source, "check": result, "attempts": attempt, "usage": usage,
            "seconds": time.monotonic() - began}


def main():
    ap = argparse.ArgumentParser(description="Turn a request in plain words into a block of FEZ code.")
    ap.add_argument("request", help="what the player wants, in their words")
    ap.add_argument("--block", help="a file holding the block as it is now (default: empty)")
    ap.add_argument("--setup", help="a file holding the patch's setup block, if the block relies on it")
    ap.add_argument("--model", default=DEFAULT_MODEL)
    ap.add_argument("--retries", type=int, default=1, help="tries after the first when FEZ refuses the block")
    a = ap.parse_args()
    current = open(a.block).read() if a.block else ""
    setup = open(a.setup).read() if a.setup else None
    r = write_block(anthropic.Anthropic(), a.request, current, setup, a.model, a.retries)
    print(r["summary"])
    print()
    print(r["source"] or "(no block)")
    problem = r["check"] and refusal_from_fez(r["check"])
    print(f"[{a.model}: {r['attempts']} attempt(s), {r['seconds']:.1f} s, "
          f"{'FEZ: ' + problem if problem else 'FEZ accepts it'}]", file=sys.stderr)


if __name__ == "__main__":
    main()
