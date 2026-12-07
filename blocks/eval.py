"""eval: how well does a model write FEZ blocks? Runs every case in cases.py through blockwriter and scores it.

For each case and model it records whether the block FEZ got was right first time, right after FEZ's complaint went
back to the model (blockwriter's retry), or wrong; then prints a table and writes a report with every block, so a
person can read what the model did as well as the score.

Run inside `nix develop .#blocks`, after `make blocks`:

    python3 blocks/eval.py --reference                  # no model: check the checks against our reference blocks
    python3 blocks/eval.py                              # Haiku and Sonnet, every case once
    python3 blocks/eval.py --models haiku:low,opus:low:fast --trials 3 --only arpeggio,climb

A model is written name:effort:how, the last two if they are wanted: haiku, sonnet or opus (or a whole model name); how hard
it thinks (low, medium, high); and "quick", no thinking before the answer (Haiku and Sonnet), or "fast", the same model
served faster at twice the price (Opus).

For the times to be fair, every model is asked each case in turn, one request at a time, so a slow spell at the API falls
on them all; and each is asked one thing first that is not counted, so that the manual is in its cache, as it is in the
headset after the first request.

Every run that uses a model costs money (a little: see the cost line at the end, which is worked out from the tokens
the API reports, at the list prices below).
"""

import argparse
import datetime
import json
import os
import statistics
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import blockwriter  # noqa: E402
from cases import CASES, patch_file  # noqa: E402

NAMES = {"haiku": "claude-haiku-5-5", "sonnet": "claude-sonnet-5-5", "opus": "claude-opus-5-5"}
# List prices in dollars for a million tokens: input, output, reading the cache. Writing the cache costs 1.25 times the
# input price. (From Anthropic's price list, December 2026; for the report only.)
PRICES = {"claude-haiku-5-5": (0.10, 0.50, 0.01), "claude-sonnet-5-5": (2.00, 10.00, 0.10), "claude-opus-5-5": (4.00, 20.00, 0.20)}


def model_settings(text, effort):
    """"opus:low:fast" as write_block's arguments."""
    name, level, how = (text.split(":") + ["", ""])[:3]
    model = NAMES.get(name, name)
    options = {}
    if how == "fast":
        options = {"speed": "fast"}
    elif how == "quick":                       # (the two models spell "no thinking" differently)
        options = {"thinking": {"type": "between_tools" if "sonnet" in model else "disabled"}}
    elif how:
        sys.exit(f"{text}: {how}? It is quick, fast or nothing")
    return dict(model=model, effort=level or effort, options=options)


def cost(settings, u):
    if settings["model"] not in PRICES:
        return 0.0
    i, o, cached = PRICES[settings["model"]]
    times = 2 if settings["options"].get("speed") == "fast" else 1
    return times * (u["input"] * i + u["cache_write"] * i * 1.25 + u["cache_read"] * cached + u["output"] * o) / 1e6


def judge(case, source):
    """Run a block through FEZ and the case's check. Returns (verdict, why): verdict "ok" or "wrong"."""
    if source is None:
        return "wrong", "no block in the answer"
    r = blockwriter.check(source, patch_file(case), case.get("number", 0))
    problem = blockwriter.refusal_from_fez(r) or case["check"](r, source)
    return ("wrong", problem) if problem else ("ok", "")


def run_reference(cases):
    """Our own blocks through the checks: each should pass. A failure here is a mistake in a check or a reference."""
    bad = total = 0
    for case in cases:
        for source in [case["reference"]] + case.get("also", []):
            verdict, why = judge(case, source)
            print(f"{case['name']:14} {verdict:5} {why}")
            total += 1
            bad += verdict != "ok"
    print(f"\n{total - bad} of {total} references pass")
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description="Score models at writing FEZ blocks.")
    ap.add_argument("--models", default="haiku,sonnet", help="separated by commas: see above")
    ap.add_argument("--trials", type=int, default=1, help="times to run each case (a model does not answer the same way twice)")
    ap.add_argument("--effort", default=blockwriter.DEFAULT_EFFORT, help="how hard a model thinks, if it does not say: low, medium, high")
    ap.add_argument("--retries", type=int, default=1)
    ap.add_argument("--only", help="case names, separated by commas")
    ap.add_argument("--no-patch", action="store_true", help="give the model only the block, not the patch it is in, to see what the patch is worth")
    ap.add_argument("--reference", action="store_true", help="check the checks against our reference blocks; no model")
    ap.add_argument("--heard", metavar="FILE:MODEL:SET", help="instead of the typed requests, what Whisper heard: a file from "
                    "transcribe.py --out, the Whisper model and the set, such as heard.json:small.en:drone")
    ap.add_argument("--report", default=os.path.join(HERE, "results"), help="directory for the report")
    a = ap.parse_args()
    cases = [c for c in CASES if not a.only or c["name"] in a.only.split(",")]
    if a.reference:
        return run_reference(cases)

    if a.heard:
        path, whisper, which = a.heard.rsplit(":", 2)
        heard = json.load(open(path))[whisper][which]
        cases = [dict(c, request=heard[c["name"]]) for c in cases if c["name"] in heard]

    import anthropic
    client = anthropic.Anthropic()
    manual = blockwriter.manual_text(os.environ["FEZ_MANUAL"])
    models = a.models.split(",")
    settings = {m: model_settings(m, a.effort) for m in models}

    def ask(model, case):
        return blockwriter.write_block(client, case["request"], case.get("block", ""), None if a.no_patch else patch_file(case),
                                       case.get("number", 0), retries=a.retries, manual=manual, **settings[model])

    spent = {m: cost(settings[m], ask(m, cases[0])["usage"]) for m in models}     # the one that is not counted (but is paid for)
    rows, lines = [], []
    for t in range(a.trials):
        for case in cases:
            for model in models:
                r = ask(model, case)
                verdict, why = judge(case, r["source"])
                # right first time, right after FEZ's complaint, or wrong
                score = ("first" if r["attempts"] == 1 else "retry") if verdict == "ok" else "wrong"
                rows.append((model, case["name"], score, r))
                spent[model] += cost(settings[model], r["usage"])
                print(f"{model:18} {case['name']:14} {score:6} {r['seconds']:5.1f} s  {why}", flush=True)
                lines += [f"### {case['name']} - {model} - {score}, {r['seconds']:.1f} s", "", f"> {case['request']}", "",
                          r["summary"], "", "```", (r["source"] or "(none)").rstrip(), "```", ""]
                if why:
                    lines += [f"Wrong: {why}", ""]

    # the table: for each model, how many came out right first time, after the retry, and wrong, and how long they took: the
    # middle one, and the one that nine in ten were quicker than. Tokens are what it wrote, its thinking with them.
    summary = ["| model | right first time | right after retry | wrong | median s | 9 in 10 under | mean s | tokens written | cost |",
               "|---|---|---|---|---|---|---|---|---|"]
    for model in models:
        mine = [row for row in rows if row[0] == model]
        n = {s: sum(1 for row in mine if row[2] == s) for s in ("first", "retry", "wrong")}
        seconds = sorted(row[3]["seconds"] for row in mine)
        nine = seconds[min(len(seconds) - 1, int(0.9 * len(seconds)))]
        tokens = sum(row[3]["usage"]["output"] for row in mine) / len(mine)
        summary.append(f"| {model} | {n['first']} | {n['retry']} | {n['wrong']} | {statistics.median(seconds):.1f} | {nine:.1f} | "
                       f"{statistics.mean(seconds):.1f} | {tokens:.0f} | ${spent[model]:.3f} |")
    print("\n" + "\n".join(summary))

    os.makedirs(a.report, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y-%m-%d-%H%M")
    path = os.path.join(a.report, f"{stamp}.md")
    with open(path, "w") as f:
        f.write(f"# Block writing, {stamp}\n\n{len(cases)} cases, {a.trials} trial(s) each, {a.retries} retry, {a.effort} effort unless it says.{' The block alone, without its patch.' if a.no_patch else ''}{' Requests as heard: ' + os.path.basename(a.heard) if a.heard else ''}\n\n")
        f.write("\n".join(summary) + "\n\n" + "\n".join(lines))
    print(f"\nreport: {os.path.relpath(path)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
