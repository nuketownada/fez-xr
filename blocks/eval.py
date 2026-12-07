"""eval: how well does a model write FEZ blocks? Runs every case in cases.py through blockwriter and scores it.

For each case and model it records whether the block FEZ got was right first time, right after FEZ's complaint went
back to the model (blockwriter's retry), or wrong; then prints a table and writes a report with every block, so a
person can read what the model did as well as the score.

Run inside `nix develop .#blocks`, after `make blocks`:

    python3 blocks/eval.py --reference                  # no model: check the checks against our reference blocks
    python3 blocks/eval.py                              # Haiku and Sonnet, every case once
    python3 blocks/eval.py --models claude-haiku-5-5 --trials 3 --only arpeggio,climb

Every run that uses a model costs money (a little: see the cost line at the end, which is worked out from the tokens
the API reports, at the list prices below).
"""

import argparse
import datetime
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import blockwriter  # noqa: E402
from cases import CASES  # noqa: E402

# List prices in dollars for a million tokens: input, output. A cache write costs 1.25 times the input price and a
# cache read a tenth of it. (From Anthropic's price list, December 2026; for the report only.)
PRICES = {"claude-haiku-5-5": (0.10, 0.50), "claude-sonnet-5-5": (2.00, 10.00), "claude-opus-5-5": (4.00, 20.00)}


def cost(model, u):
    if model not in PRICES:
        return 0.0
    i, o = PRICES[model]
    return (u["input"] * i + u["cache_write"] * i * 1.25 + u["cache_read"] * i * 0.1 + u["output"] * o) / 1e6


def judge(case, source):
    """Run a block through FEZ and the case's check. Returns (verdict, why): verdict "ok" or "wrong"."""
    if source is None:
        return "wrong", "no block in the answer"
    r = blockwriter.check(source, case.get("setup"))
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
    ap.add_argument("--models", default="claude-haiku-5-5,claude-sonnet-5-5")
    ap.add_argument("--trials", type=int, default=1, help="times to run each case (a model does not answer the same way twice)")
    ap.add_argument("--effort", default=blockwriter.DEFAULT_EFFORT, help="how hard the model thinks: low, medium, high")
    ap.add_argument("--retries", type=int, default=1)
    ap.add_argument("--only", help="case names, separated by commas")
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
    rows, lines = [], []
    for model in models:
        for case in cases:
            for t in range(a.trials):
                r = blockwriter.write_block(client, case["request"], case.get("block", ""), case.get("setup"),
                                            model, a.retries, manual, a.effort)
                verdict, why = judge(case, r["source"])
                # right first time, right after FEZ's complaint, or wrong
                score = ("first" if r["attempts"] == 1 else "retry") if verdict == "ok" else "wrong"
                rows.append((model, case["name"], score, r))
                print(f"{model:18} {case['name']:14} {score:6} {r['seconds']:5.1f} s  {why}", flush=True)
                lines += [f"### {case['name']} - {model} - {score}", "", f"> {case['request']}", "",
                          r["summary"], "", "```", (r["source"] or "(none)").rstrip(), "```", ""]
                if why:
                    lines += [f"Wrong: {why}", ""]

    # the table: for each model, how many cases came out right first time, after the retry, and wrong
    summary = ["| model | right first time | right after retry | wrong | mean seconds | cost |", "|---|---|---|---|---|---|"]
    for model in models:
        mine = [row for row in rows if row[0] == model]
        n = {s: sum(1 for row in mine if row[2] == s) for s in ("first", "retry", "wrong")}
        seconds = sum(row[3]["seconds"] for row in mine) / len(mine)
        dollars = sum(cost(model, row[3]["usage"]) for row in mine)
        summary.append(f"| {model} | {n['first']} | {n['retry']} | {n['wrong']} | {seconds:.1f} | ${dollars:.3f} |")
    print("\n" + "\n".join(summary))

    os.makedirs(a.report, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y-%m-%d-%H%M")
    path = os.path.join(a.report, f"{stamp}.md")
    with open(path, "w") as f:
        f.write(f"# Block writing, {stamp}\n\n{len(cases)} cases, {a.trials} trial(s) each, {a.retries} retry, {a.effort} effort.{' Requests as heard: ' + os.path.basename(a.heard) if a.heard else ''}\n\n")
        f.write("\n".join(summary) + "\n\n" + "\n".join(lines))
    print(f"\nreport: {os.path.relpath(path)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
