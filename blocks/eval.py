"""eval: how well does a model change FEZ patches? Runs every case in cases.py through patchwriter and scores it.

For each case and model it records whether the patch was right first time, right after FEZ's complaint went back to the
model (patchwriter's retry), or wrong; then prints a table and writes a report with every answer, so a person can read what
the model did as well as the score. `--performance` runs the script in cases.py instead: each request is about the patch the
one before left, and is right only if all the parts so far are still heard.

Run inside `nix develop .#blocks`, after `make blocks`:

    python3 blocks/eval.py --reference                  # no model: check the checks against our reference blocks
    python3 blocks/eval.py                              # the model the headset uses, every case once
    python3 blocks/eval.py --performance --trials 3
    python3 blocks/eval.py --models haiku:low,opus:low:fast --trials 3 --only arpeggio,climb
    python3 blocks/eval.py --rescore blocks/results/2026-12-14-1758.md   # the answers in a report, scored by today's checks

A model is written name:effort:how, the last two if they are wanted: haiku, sonnet or opus (or a whole model name); how hard
it thinks (low, medium, high); and "quick", no thinking before the answer (Haiku and Sonnet, or a model in llama-server, such
as qwen::quick), "fast", the same model served faster at twice the price (Opus), or "reasoning", the effort given through
OpenRouter's own setting rather than the API's (moonshotai/kimi-k3:high:reasoning: it thinks far longer that way).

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
import re
import statistics
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import patchwriter  # noqa: E402
from cases import BLANK, CASES, PERFORMANCE, SECONDS, Playing, hear_all, patch_file  # noqa: E402

NAMES = {"haiku": "claude-haiku-5-5", "sonnet": "claude-sonnet-5-5", "opus": "claude-opus-5-5"}
# List prices in dollars for a million tokens: input, output, reading the cache. Writing the cache costs 1.25 times the
# input price. (From Anthropic's price list, December 2026; for the report only.)
PRICES = {"claude-haiku-5-5": (0.10, 0.50, 0.01), "claude-sonnet-5-5": (2.00, 10.00, 0.10), "claude-opus-5-5": (4.00, 20.00, 0.20)}


def model_settings(text, effort):
    """"opus:low:fast" as write_changes's arguments."""
    name, level, how = (text.split(":") + ["", ""])[:3]
    model = NAMES.get(name, name)
    options = {}
    if how == "fast":
        options = {"speed": "fast"}
    elif how == "quick" and model.startswith("claude"):   # (the two models spell "no thinking" differently)
        options = {"thinking": {"type": "between_tools" if "sonnet" in model else "disabled"}}
    elif how == "quick":                       # a model in llama-server: it ignores the API's thinking setting, but passes this
        options = {"extra_body": {"chat_template_kwargs": {"enable_thinking": False}}}   # to the model's chat template
    elif how == "reasoning":                   # through OpenRouter: its own setting, which Kimi K3 thinks far longer for (5,400
        return dict(model=model, effort=None,  # tokens on a test, against 1,000 for the API's "high"); sent alone, as the API's
                    options={"extra_body": {"reasoning": {"effort": level or effort}}})   # would win if both were
    elif how:
        sys.exit(f"{text}: {how}? It is quick, fast, reasoning or nothing")
    return dict(model=model, effort=level or effort, options=options)


def cost(settings, u):
    """Dollars: what the service said it cost (OpenRouter reports it), or else worked out from the tokens at the prices above."""
    if u.get("cost"):
        return u["cost"]
    if settings["model"] not in PRICES:
        return 0.0
    i, o, cached = PRICES[settings["model"]]
    times = 2 if settings["options"].get("speed") == "fast" else 1
    return times * (u["input"] * i + u["cache_write"] * i * 1.25 + u["cache_read"] * cached + u["output"] * o) / 1e6


def listen(patch, changes=""):
    """The patch with the changes in, played: (a Playing, None), or (None, FEZ's complaint)."""
    r = patchwriter.play(patch, changes, SECONDS)
    problem = patchwriter.refusal_from_fez(r)
    return (None, problem) if problem else (Playing(r), None)


def judge(case, changes):
    """What is wrong with the changes by the case's check, or None."""
    if changes is None:
        return "no changes in the answer"
    patch = patch_file(case["patch"])
    playing, problem = listen(patch, changes)
    return problem or case["check"](playing, listen(patch)[0])


def judge_performance(n, patch, changes):
    """What is wrong after request n (from 0) of the performance, or None: every part so far must be heard. Also the patch it leaves."""
    if changes is None:
        return "no changes in the answer", patch
    playing, problem = listen(patch, changes)
    if problem:
        return problem, patch
    return "; ".join(f"({k}) {why}" for k, why in hear_all(playing, n + 1)) or None, playing.patch


def served_summary(rows, models):
    """Through OpenRouter, which sends each request to one of several providers: who served the requests, and what the cache
    did. A request counts as cached when most of what it sent (the manual, mostly) was read from the provider's cache.
    Lines for under the table; none when no provider was named (not OpenRouter)."""
    out = []
    for model in models:
        calls = [c for row in rows if row[0] == model for c in row[3]["calls"] if c["provider"]]
        if not calls:
            continue
        providers = {}
        for c in calls:
            providers[c["provider"]] = providers.get(c["provider"], 0) + 1
        parts = []
        for name, group in (("cached", [c for c in calls if c["cached"] > c["input"] / 2]),
                            ("not cached", [c for c in calls if c["cached"] <= c["input"] / 2])):
            if group:
                costs = [c["cost"] for c in group if c["cost"]]
                parts.append(f"{len(group)} {name}, median {statistics.median(c['seconds'] for c in group):.1f} s"
                             + (f", mean ${statistics.mean(costs):.4f}" if costs else ""))
        busy = [c for c in calls if c["failed"]]
        own = sum(1 for c in calls if c.get("own_key"))
        waits = sum(row[3]["waited"] for row in rows if row[0] == model)
        out += ["", f"{model}: {len(calls)} requests, served by " + ", ".join(f"{p} ({n})" for p, n in sorted(providers.items(), key=lambda x: -x[1]))
                + ". " + "; ".join(parts) + "."
                + (f" {len(busy)} answered only after the service was busy or failed, {waits:.0f} s of waiting in all, which the times leave out." if busy else "")
                + (f" {own} of {len(calls)} went through your own key at the provider (BYOK); the rest were paid from OpenRouter's credits." if own else "")]
    return out


def rescore(path):
    """The cases' answers in a report, scored again by the checks and FEZ as they are now (no model is asked): for after a
    check is mended, or the checker was wrong. A note goes at the top of the report; the marks below it stay the first
    scoring's. Only an answer's last attempt is in a report, so an answer that is right now counts as "right", not "first"
    or "retry". The performance is left alone: each of its requests is about the patch the one before left."""
    text = open(path).read()
    answers = re.findall(r"^### (.+?) - (\S+) - (first|retry|wrong), [\d.]+ s\n\n> .*?\n```\n(.*?)```", text, re.S | re.M)
    by_name = {c["name"]: c for c in CASES}
    counts, changed = {}, []
    for name, model, was, changes in answers:
        if name not in by_name:
            continue                                            # (a performance step)
        why = judge(by_name[name], None if changes.strip() == "(none)" else changes)
        now = "wrong" if why else was if was != "wrong" else "right"
        counts.setdefault(model, {"first": 0, "retry": 0, "right": 0, "wrong": 0})[now] += 1
        if (now == "wrong") != (was == "wrong"):
            changed.append(f"{name} ({model}): {was}, now {now}" + (f": {why}" if why else ""))
        print(f"{model:18} {name:16} {was:6} -> {now:6} {why or ''}", flush=True)
    stamp = datetime.datetime.now().strftime("%Y-%m-%d %H:%M")
    note = [f"**Scored again** ({stamp}, `eval.py --rescore`): " + "; ".join(
        f"{m}: {n['first']} right first time, {n['retry']} after the retry, {n['right']} right (the retry not known), {n['wrong']} wrong"
        for m, n in counts.items()) + ". The marks below are the first scoring's." +
        (" What changed: " + "; ".join(changed) + "." if changed else " Nothing changed."), ""]
    lines = text.split("\n")
    lines[2:2] = note                                           # under the title
    open(path, "w").write("\n".join(lines))
    print("\n" + note[0])
    return 0


def run_reference(cases):
    """Our own changes through the checks: each should pass, and changing nothing should not. A failure here is a mistake in a
    check or a reference."""
    bad = total = 0

    def say(name, why):
        nonlocal bad, total
        print(f"{name:16} {'wrong' if why else 'ok':5} {why or ''}")
        total += 1
        bad += bool(why)

    for case in cases:
        for changes in [case["reference"]] + case.get("also", []):
            say(case["name"], judge(case, changes))
        if not judge(case, ""):
            say(case["name"], "passes with nothing changed")
        # A model's changes may leave anything playing, or nothing: every check must say what is wrong with silence, or pass
        # it (silence can be right, for "mute it"), but never fail itself, which would stop a run (check_finer did, 14 Dec 2026).
        try:
            judge(case, "".join(f"pulser {i} on 0 rate 120\n" for i in range(4)))
        except Exception as e:
            say(case["name"], f"its check fails on a patch that plays nothing: {type(e).__name__}: {e}")
    patch = patch_file(BLANK)
    for n, line in enumerate(PERFORMANCE):
        if n and not judge_performance(n, patch, "")[0]:
            say(f"performance {n + 1}", "passes with nothing changed")
        why, patch = judge_performance(n, patch, line["reference"])
        say(f"performance {n + 1}", why)
    print(f"\n{total - bad} of {total} references pass")
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description="Score models at changing FEZ patches.")
    ap.add_argument("--models", default="opus:low:fast", help="separated by commas: see above")
    ap.add_argument("--trials", type=int, default=1, help="times to run each case (a model does not answer the same way twice)")
    ap.add_argument("--effort", default=patchwriter.DEFAULT_EFFORT, help="how hard a model thinks, if it does not say: low, medium, high")
    ap.add_argument("--retries", type=int, default=1)
    ap.add_argument("--only", help="case names, separated by commas")
    ap.add_argument("--performance", action="store_true", help="the script, request after request, instead of the cases")
    ap.add_argument("--reference", action="store_true", help="check the checks against our own changes; no model")
    ap.add_argument("--rescore", metavar="REPORT", help="score the answers in a report again, by today's checks; no model")
    ap.add_argument("--no-manual", action="store_true", help="no manual in the prompt: for a model fine-tuned on FEZ "
                    "(the instructions alone, as fez-distill's training examples have)")
    ap.add_argument("--provider", help="through OpenRouter: only this provider serves the model (as its endpoints list names it)")
    ap.add_argument("--heard", metavar="FILE:MODEL:SET", help="instead of the typed requests, what Whisper heard: a file from "
                    "transcribe.py --out, the Whisper model and the set, such as heard.json:small.en:drone")
    ap.add_argument("--report", default=os.path.join(HERE, "results"), help="directory for the report")
    a = ap.parse_args()
    cases = [c for c in CASES if not a.only or c["name"] in a.only.split(",")]
    if a.reference:
        return run_reference(cases)
    if a.rescore:
        return rescore(a.rescore)

    if a.heard:
        path, whisper, which = a.heard.rsplit(":", 2)
        heard = json.load(open(path))[whisper][which]
        cases = [dict(c, request=heard[c["name"]]) for c in cases if c["name"] in heard]

    import anthropic
    # The SDK's own retries are off: patchwriter.ask_model tries again itself, and keeps the waits out of the times. A provider
    # through OpenRouter may be busy for a while (429); pinned to one (--provider) there is nowhere else to go, hence 8 tries.
    client = anthropic.Anthropic(max_retries=0)
    manual = "" if a.no_manual else patchwriter.manual_text(os.environ["FEZ_MANUAL"])
    models = a.models.split(",")
    settings = {m: model_settings(m, a.effort) for m in models}
    if a.provider:                             # OpenRouter: only this provider, so its cache stays warm and the model is one build
        for s in settings.values():
            s["options"] = dict(s["options"], extra_body=dict(s["options"].get("extra_body", {}),
                                                              provider={"order": [a.provider], "allow_fallbacks": False}))

    def ask(model, request, patch, chosen=0):
        return patchwriter.write_changes(client, request, patch, chosen, retries=a.retries, manual=manual, busy_tries=8, **settings[model])

    # the one that is not counted (but is paid for)
    spent = {m: cost(settings[m], ask(m, cases[0]["request"], patch_file(cases[0]["patch"]))["usage"]) for m in models}
    rows, lines = [], []

    # The report: written again after every answer, so a run that is stopped part way (a slow model) keeps what it has done;
    # the table goes at its top once the run is finished.
    os.makedirs(a.report, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y-%m-%d-%H%M")
    path = os.path.join(a.report, f"{stamp}.md")

    def write_report(summary):
        with open(path, "w") as f:
            f.write(f"# Changing patches, {stamp}\n\n{'The performance' if a.performance else str(len(cases)) + ' cases'}, {a.trials} trial(s) each, {a.retries} retry, {a.effort} effort unless it says.{' Requests as heard: ' + os.path.basename(a.heard) if a.heard else ''}{' No manual in the prompt.' if a.no_manual else ''}\n\n")
            f.write("\n".join(summary) + "\n\n" + "\n".join(lines))

    def note(model, name, request, r, why):
        """One answer, scored: right first time, right after FEZ's complaint, or wrong."""
        score = "wrong" if why else "first" if r["attempts"] == 1 else "retry"
        rows.append((model, name, score, r))
        spent[model] += cost(settings[model], r["usage"])
        print(f"{model:18} {name:16} {score:6} {r['seconds']:5.1f} s  {why or ''}", flush=True)
        served = [f"- {c['provider']}: {c['input']} tokens in, {c['cached']} of them from its cache, {c['seconds']:.1f} s"
                  + (f", ${c['cost']:.4f}" if c["cost"] else "") + (", your key" if c.get("own_key") else "")
                  + (f" (after {c['failed']} busy or failed {'try' if c['failed'] == 1 else 'tries'}, {r['waited']:.1f} s of waiting)" if c["failed"] else "")
                  for c in r["calls"] if c["provider"]]
        lines.extend([f"### {name} - {model} - {score}, {r['seconds']:.1f} s", "", f"> {request}", "", r["summary"], "",
                      "```", (r["changes"] or "(none)").rstrip(), "```", ""] + ([f"Wrong: {why}", ""] if why else [])
                     + (served + [""] if served else []))
        write_report(["(Not finished: the table comes at the end.)"])

    for t in range(a.trials):
        if a.performance:
            for model in models:
                patch = patch_file(BLANK)
                for n, line in enumerate(PERFORMANCE):
                    r = ask(model, line["request"], patch)
                    why, patch = judge_performance(n, patch, r["changes"])
                    note(model, f"performance {n + 1}", line["request"], r, why)
            continue
        for case in cases:
            for model in models:
                r = ask(model, case["request"], patch_file(case["patch"]), case.get("chosen", 0))
                note(model, case["name"], case["request"], r, judge(case, r["changes"]))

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
    summary += served_summary(rows, models)
    print("\n" + "\n".join(summary))

    write_report(summary)
    print(f"\nreport: {os.path.relpath(path)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
