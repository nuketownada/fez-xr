"""patchwriter: turn what a player asks for, in plain words, into changes to the FEZ patch they are playing.

This is the part of FEZ by voice that writes (see README.md here). In the headset, speech recognition running on this
machine turns what the player says into text; the text comes here.

How one request goes:
  1) The model is given FEZ's whole manual (the language, every word, every register), the whole patch as it plays now (as
     FEZ saves one), and what the player asked for. It answers with a sentence saying what it did, and the lines of the patch
     that are to be different (src/changes.h has the form). It can change anything a patch holds: registers, routes, pulsers,
     and the code in the blocks.
  2) The changes are tried with FEZ itself: build/fez-play puts them into the patch and plays it on a quiet synth (see
     fez_play.c). The model can be wrong; FEZ cannot.
  3) If FEZ refuses them (a name that is not there, a block that does not compile, or that faults when it runs), FEZ's own
     error goes back to the model, and it tries again, up to `retries` times.
Nothing here plays anything: in the headset the player sees the changes and says yes first.

Run inside `nix develop .#blocks` (which supplies the SDK and FEZ's manual), after `make blocks`:

    python3 blocks/patchwriter.py "four on the floor kick at 138" [--patch FILE] [--chosen N] [--model MODEL]

The API key comes from the environment as the SDK finds it: ANTHROPIC_API_KEY, or a profile from `ant auth login`.
"""

import argparse
import html
import json
import os
import re
import subprocess
import sys
import tempfile
import time

import anthropic

HERE = os.path.dirname(os.path.abspath(__file__))
CHECKER = os.environ.get("FEZ_PLAY") or os.path.join(HERE, "..", "build", "fez-play")
# The first line of a patch file: FEZ's PATCH_FILE_VERSION (patchfile.h), as fez-xr writes one. A file that says it is older
# is read by older rules (in version 7 the scale numbers changed, and FEZ renumbers an old file's), so it must say this.
PATCH_HEADER = "FEZ PATCH 7"
BLANK = PATCH_HEADER + "\nname (blank)\nlevel 16384\n" + "".join(f"pulser {i} on 0 rate 120\n" for i in range(4))

# Opus, thinking little, in its fast mode: the quickest of those tried, and the most often right (README.md has the scores and
# what each costs; Josh, 7 Dec 2026).
DEFAULT_MODEL = "claude-opus-5-5"
DEFAULT_EFFORT = "low"                    # how hard it thinks before it answers: low, medium, high ... More is slower
DEFAULT_OPTIONS = {"speed": "fast"}       # only for DEFAULT_MODEL: not every model has a fast mode

# What the model is told about its job. FEZ's manual follows it (see system_prompt), so this part only has to say what
# is special about changing a patch for someone in a headset.
INSTRUCTIONS = """\
You change the patch of FEZ, a small synthesiser programmed in a Forth-like language, while someone plays it. FEZ's whole \
manual is below: the language, every word and every register. Use only what the manual has; FEZ has nothing else.

The player is wearing a VR headset. They say what they want to hear, and you change the patch so that they hear it. Their \
words come from speech recognition, so a name may be misheard (\"cut off\" for CUTOFF, \"dry of\" for DRIVE, \"L F O\" for \
LFO): read them as a musician would mean them. They describe music, not code.

You are given the whole patch as it is now, as FEZ saves it: a line for each pulser, for each register that is not at its \
default (reg; the manual's register list has the defaults), for each route of the modulation matrix, for the automaton and \
the Lorenz attractor, then the source of every block that has any. BPn is the mask of pulsers that run block n.

Answer with one plain sentence saying what you did, for the player to read, then the changes in a fenced code block, and \
nothing else. The changes are only the lines of the patch that are to be different, each in the patch's own form:

Adds a hi-hat on the offbeats, and opens the filter a little.
```
reg CUTOFF 15000
pulser 1 on 1 rate 276
route LZX FOLD 9000
reg BP4 2
block 4
> \\ offbeat hat
> ...
remove route LFO CUTOFF
remove block 7
remove reg DRIVE
```
- What you do not name stays exactly as it is, and plays on.
- A block is always given whole: its new source replaces the old. Each line of it starts with "> ".
- remove takes a route out, empties a block, or puts a register back to its default. Only those three can be removed. To stop \
a pulser, turn it off.
- Writing GATE, CASTEP, RUN and the like with a reg line makes that happen once, now.
- If FEZ cannot do what they ask, say so in the sentence and leave the code block empty.

How to change a patch well:
- Change as little as does it. Keep what plays playing, and keep blocks' comments where they still hold.
- Set a register with a reg line if it only needs a value.
- When a setting should follow something that moves (the LFO sweeping the cutoff, the attractor bending the pitch, the \
envelope opening the fold, the automaton's density deciding how much echo), use a route: one line, and no code. Routes are \
FEZ's own way to do it, the player can see and move them on the rack, and they leave the blocks free. A route adds weight \
/ 32768 times the source to the register's own value, so set that value where the swing starts or centres. Write code for \
what a route cannot do: steps, counts, notes, choices, timing, anything with an if in it.
- A block that writes a register each time it runs wins over a reg line. Look for that first, and change the block instead.
- Put a new part in an empty block, and wire it: nothing runs a block until its BPn names a pulser that is on.
- FEZ has two voices, each playing one note at a time, so think which part goes where. Parts that fall in each other's gaps, \
as a bass between the kicks, take turns on the main voice, best in one block, which sets the sound for each note. Keep the \
mod voice for a part that sounds over those, such as a lead or a drone.
- A chord progression moves the parts that are there: the bass plays each chord's root. Add an arpeggio only if they ask for one.
- When they name something the patch has (the counter, the bass line, the lead), find which block or register it is. They \
also have one block chosen, which they are looking at: \"this\" or \"it\" may mean that one.
- A part that has to stay in time with another follows the same count: read the step count another block keeps in a scratch \
register (S0 to S15), do not advance it twice, and do not use a scratch register that something else uses.
- When you start a beat, make room for what will be asked next: run the block in sixteenth notes, and keep a count of the \
steps of a four bar loop (0 to 63) in a scratch register, with a comment saying so.
- If a rhythm needs finer steps than the pulser has, change the pulser and every block that counts on it, so that they all \
still play in time.
- For \"more\", \"less\", \"twice as fast\" or \"as it is now\", start from the values in the patch.
- To drive something that is there from a new source (\"pick the lead's notes from the automaton's density\"), keep what it \
has (its notes, its rhythm, its sound) and change only what chooses among them.
- You may be told what happened before: what they asked for, what you offered, and whether they said yes or no. Read a new \
request in its light: \"no\", \"not like that\" or \"I meant ...\" is about the last one. If they said yes to it, it is in \
the patch, and the history has the changes that would take it back, so you can see what was there before. If they said \
no, none of it is in the patch, but you can see what they turned down.

Rules for a block:
- At most 128 tokens (slots), and 1278 characters. There are no negative numbers to type in code: write 5 NEG for -5. (A reg \
or route line can have -5.)
- SKIP skips the next token when the flag is 0, so "flag SKIP EXIT" leaves the block when the flag is true. A jump to a \
label (1 JZ ... 1 L) is harder to get wrong.
- Begin with a short comment line saying what the block does, as FEZ's own examples do."""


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


def system_text(manual):
    """What the model is told about its job: the instructions, then FEZ's manual. With no manual (""), the instructions
    alone: what a model fine-tuned on FEZ is told (fez-distill's training examples, and eval.py --no-manual), as it is to
    know FEZ itself."""
    return INSTRUCTIONS + "\n\n<manual>\n" + manual + "\n</manual>" if manual else INSTRUCTIONS


def system_prompt(manual):
    """system_text, marked for caching: it is the same for every request, so after the first the API reads it from its
    cache at a tenth of the price."""
    return [{"type": "text", "text": system_text(manual), "cache_control": {"type": "ephemeral"}}]


def play(patch, changes="", seconds=16):
    """Ask FEZ: build/fez-play puts the changes into the patch and plays it (see fez_play.c). Returns its answer as a dict."""
    with tempfile.TemporaryDirectory() as tmp:
        paths = [os.path.join(tmp, name) for name in ("patch.fez", "changes")]
        for path, text in zip(paths, (patch, changes)):
            with open(path, "w") as f:
                f.write(text)
        out = subprocess.run([CHECKER, "--seconds", str(seconds), "--changes", paths[1], paths[0]], stdout=subprocess.PIPE, text=True, check=True).stdout
    return json.loads(out)


def refusal_from_fez(result):
    """FEZ's complaint about the changes, in a sentence, or None if it has none."""
    if not result["ok"]:
        return f"FEZ would not take the changes: {result['error']}."
    if result["faults"]:
        return "FEZ took the changes, but then " + " and ".join(f"block {b} faulted when it ran ({why})" for b, why in result["faults"]) + "."
    return None


def parse_answer(text):
    """The model's sentence and changes, from its answer. The changes are the first fenced code block ("" if it is empty)."""
    m = re.search(r"```[A-Za-z]*\n(.*?)```", text, re.S)
    if not m:
        return text.strip(), None
    changes = m.group(1).strip()
    return text[:m.start()].strip(), changes + "\n" if changes else ""


def reported_cost(usage):
    """Dollars, if the service says (OpenRouter does), else None. With your own key at the provider (OpenRouter's BYOK),
    OpenRouter charges nothing and says 0: the provider's own charge is then the upstream cost it also reports."""
    cost = getattr(usage, "cost", None)
    if getattr(usage, "is_byok", False):
        details = getattr(usage, "cost_details", None) or {}
        cost = details.get("upstream_inference_cost") if isinstance(details, dict) else getattr(details, "upstream_inference_cost", None)
    return cost


def ask_model(client, asked, options, tries, dropped):
    """One request to the model. A service that is busy (429), failing (5xx) or out of reach is asked again, up to `tries`
    more times, after the wait it asks for (else 1, 2, 4 ... seconds), unless the player has dropped the request meanwhile.
    (The clients are made with the SDK's own retries off, so that this is the only place that tries again, and so that the
    time of the request that answered can be told from the waits before it.)
    Returns the answer; the seconds the request that answered took, not the waits or failed tries before it; how many tries
    failed; the seconds lost to them; and the options as they ended up (Opus's fast mode has a limit of its own: at it, the
    usual speed is asked for at once, since it is better than no answer)."""
    failed, lost = 0, 0.0
    while True:
        sent = time.monotonic()
        try:
            return client.messages.create(**asked, **options), time.monotonic() - sent, failed, lost, options
        except anthropic.RateLimitError:
            if "speed" in options:
                options = {k: v for k, v in options.items() if k != "speed"}
                lost += time.monotonic() - sent
                continue
            error = sys.exc_info()[1]
        except (anthropic.InternalServerError, anthropic.APIConnectionError) as e:
            error = e
        failed += 1
        if failed > tries or dropped():
            raise error
        response = getattr(error, "response", None)
        asks = response.headers.get("retry-after") if response is not None else None
        wait = float(asks) if asks and asks.replace(".", "", 1).isdigit() else 2.0 ** (failed - 1)
        time.sleep(min(wait, 30.0))
        lost += time.monotonic() - sent


def request_text(request, patch, chosen=0, pending="", history=""):
    """What the model is told about one request: what happened before, the patch, the chosen block, any changes on show, and
    what the player said (see write_changes for each). The one place it is worded: fez-distill's training examples use it
    too, so that a model trained on them is asked exactly as the headset asks."""
    context = ""
    if history.strip():
        context += ("What happened before, oldest first. The patch below already has every change they said yes to.\n"
                    "<history>\n" + history.strip() + "\n</history>\n\n")
    context += f"The patch:\n<patch>\n{patch.strip()}\n</patch>\n\nThe player has block {chosen} chosen.\n"
    if pending:
        context += ("\nYou have already offered these changes to it, and they are not in the patch yet:\n```\n" + pending.strip() + "\n```\n"
                    "What the player says now is about those. Answer with all the changes to the patch above, these included as far as they still hold.\n")
    return context + f"\nThe player said: \"{request}\""


def write_changes(client, request, patch, chosen=0, pending="", model=DEFAULT_MODEL, retries=1, manual=None,
                  effort=DEFAULT_EFFORT, clean=lambda text: text, options=None, history="", dropped=lambda: False,
                  busy_tries=1):
    """One request, as described at the top, about a patch (the text of a patch file). `chosen` is the block the player has in
    front of them. `pending` are changes they have on show and have not said yes to: they are saying what to change in those.
    `history` is what became of the last requests, in words (src/talk.c writes it). `dropped()` is true once the player has
    given this request up: then the model is not asked (again). `clean` is done to the changes before FEZ tries them. `options` are more settings for the API's request, such as
    {"speed": "fast"} (None: DEFAULT_OPTIONS, if it is the default model). `busy_tries`: how many more times a service that is
    busy or failing is asked (ask_model); `retries` is about FEZ's complaints, not that.
    Returns a dict: the last answer as written ("answer"), its summary and changes (changes None if there were none to be found in the answer, ""
    if it changes nothing), what FEZ made of them, how many attempts it took, the tokens used, and how long it took: without
    the waits for a busy service (each call says how many tries failed, and those waits are in "waited")."""
    if manual is None:                    # (not given: FEZ's own; "" is no manual at all, see system_text)
        manual = manual_text(os.environ["FEZ_MANUAL"])
    if options is None:
        options = DEFAULT_OPTIONS if model == DEFAULT_MODEL else {}
    messages = [{"role": "user", "content": request_text(request, patch, chosen, pending, history)}]
    usage = {"input": 0, "cache_write": 0, "cache_read": 0, "output": 0, "cost": 0.0}   # cost: dollars, if the service says (OpenRouter does)
    began, waited = time.monotonic(), 0.0
    calls = []                            # each request to the model: who served it (OpenRouter says), its tokens, cost and time
    summary, changes, result, answer = "", None, None, ""
    for attempt in range(1, retries + 2):
        if dropped():
            break
        asked = dict(model=model, max_tokens=16000, system=system_prompt(manual), messages=messages)
        if effort:                        # (None: the effort goes some other way, in the options)
            asked["output_config"] = {"effort": effort}
        response, seconds, failed, lost, options = ask_model(client, asked, options, busy_tries, dropped)
        waited += lost
        u = response.usage
        usage["input"] += u.input_tokens
        usage["cache_write"] += u.cache_creation_input_tokens or 0
        usage["cache_read"] += u.cache_read_input_tokens or 0
        usage["output"] += u.output_tokens
        usage["cost"] += reported_cost(u) or 0.0
        calls.append({"provider": getattr(response, "provider", None), "input": u.input_tokens + (u.cache_read_input_tokens or 0),
                      "cached": u.cache_read_input_tokens or 0, "cost": reported_cost(u), "seconds": seconds,
                      "own_key": getattr(u, "is_byok", None),   # OpenRouter: true if your own key at the provider served it (BYOK)
                      "failed": failed})
        if response.stop_reason == "refusal":
            summary, changes, result = "(the model declined)", None, None
            break
        answer = "".join(b.text for b in response.content if b.type == "text")
        summary, changes = parse_answer(answer)
        if changes is None:
            result, complaint = None, "There was no fenced code block in your answer. Answer in the form asked for."
        else:
            changes = clean(changes)
            result = play(patch, changes)
            complaint = refusal_from_fez(result)
        if complaint is None or attempt > retries:
            break
        # 3) FEZ's own words go back, and the model tries again. (The whole answer is passed back unchanged, as the
        #    API expects a conversation to be.)
        messages.append({"role": "assistant", "content": response.content})
        messages.append({"role": "user", "content": complaint + " None of the changes are in the patch. Answer again, with all of them."})
    return {"summary": summary, "changes": changes, "played": result, "attempts": attempt, "usage": usage, "calls": calls,
            "answer": answer,             # the last answer as the model wrote it (its text, without any thinking)
            "seconds": time.monotonic() - began - waited, "waited": waited}


def main():
    ap = argparse.ArgumentParser(description="Turn a request in plain words into changes to a FEZ patch.")
    ap.add_argument("request", help="what the player wants, in their words")
    ap.add_argument("--patch", help="the patch, a .fez file (default: a blank one)")
    ap.add_argument("--chosen", type=int, default=0, help="the block the player has chosen (default 0)")
    ap.add_argument("--model", default=DEFAULT_MODEL)
    ap.add_argument("--retries", type=int, default=1, help="tries after the first when FEZ refuses the changes")
    a = ap.parse_args()
    r = write_changes(anthropic.Anthropic(max_retries=0), a.request, open(a.patch).read() if a.patch else BLANK, a.chosen, model=a.model, retries=a.retries)
    print(r["summary"])
    print()
    print(r["changes"] or "(no changes)")
    problem = r["played"] and refusal_from_fez(r["played"])
    print(f"[{a.model}: {r['attempts']} attempt(s), {r['seconds']:.1f} s, {problem or 'FEZ accepts them'}]")


if __name__ == "__main__":
    main()
