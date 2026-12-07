"""The test cases for blockwriter: things a player might say, and how to tell whether the block that comes back does it.

Each case has:
  request    what the player says, as speech recognition might write it down (some on purpose with names misheard)
  block      the block as it is before (often empty)
  patch      the rest of the patch, as patch_file takes it (other blocks, registers, pulsers), if the request leans on it
  number     which block of the patch it is (default 0)
  reference  a block of ours that does what was asked: `eval.py --reference` checks the checks against these, with no
             model and no API key, so a check that is wrong is found before it marks a model down
  also       other right answers, written another way, which the check must pass too (some are from a model)
  check      a function given FEZ's report on the block (from build/fez-block: what it wrote, run by run) and the
             block's source; it returns None if the block does what was asked, or a sentence saying what is wrong

The checks look at what the block does when FEZ runs it, never at how it is written, since there are many right ways
to write a block. Each one allows what a musician would accept, no more.

None of these is copied from FEZ's manual: the model is given the manual, so a case whose answer is printed there would
test only whether it can copy.

Pitches: 256 to a semitone, C4 is 15360 (so C3 is 12288). FEZ's colours are tuned justly, so a note of a scale may be a
little off the equal-tempered semitone; checks round to the nearest semitone.
"""

SEMITONE = 256
C3, C4 = 12288, 15360
RUNS = 64          # fez-block's default: the block runs this many times
TRACE = 32         # and the first 32 runs are reported one by one


# ---------------------------------------------------------------- helpers for the checks

def wrote(r, name):
    """FEZ's record of the block's writes to one register, or None if it never wrote there."""
    return r["writes"].get(name)


def pitch_class(p):
    """0 for any C, 1 for C#, ... 11 for B, to the nearest semitone."""
    return round(p / SEMITONE) % 12


def runs_with(r, name):
    """The runs (of the first TRACE) in which the block wrote this register."""
    return [i for i, run in enumerate(r["trace"]) if name in run]


def series(r, name):
    """The value written to a register, run by run, for the runs (of the first TRACE) that wrote it."""
    return [run[name] for run in r["trace"] if name in run]


def every_run_plays(r):
    return None if r["gates"] == r["runs"] else f"played on {r['gates']} of {r['runs']} runs, not every one"


def in_scale(r, classes, what):
    p = wrote(r, "PITCH")
    if not p:
        return "never set PITCH"
    off = sorted({pitch_class(v) for v in p["values"]} - set(classes))
    return f"notes outside {what}: pitch classes {off}" if off else None


def route(r, src, dst):
    """The weight of a route from src to dst that the block made, or None."""
    for s, d, w in r["routes"]:
        if s == src and d == dst:
            return w
    return None


def first_problem(*problems):
    return next((p for p in problems if p), None)


# ---------------------------------------------------------------- the patches the cases start from

def patch_file(case):
    """The case's patch as FEZ saves one (patchfile.h), with the block as it is before in its place. With nothing else said,
    it is only that block, run by pulser 0 twice a second."""
    number, p = case.get("number", 0), case.get("patch", {})
    blocks = {**p.get("blocks", {}), number: case.get("block", "")}
    lines = ["FEZ PATCH 5", "name " + p.get("name", "Untitled"), "level 16384"]
    lines += [f"pulser {i} on {int(i in p.get('pulsers', {0: 120}))} rate {p.get('pulsers', {0: 120}).get(i, 120)}" for i in range(4)]
    lines += [f"reg {name} {value}" for name, value in {f"BP{number}": 1, **p.get("regs", {})}.items()]
    lines += [f"route {r}" for r in p.get("routes", [])] + [p.get("ca", "ca 30 10836 0 4"), "lz 8000 15291 4"]
    for i in sorted(blocks):
        if blocks[i].strip():
            lines += [f"block {i}"] + ["> " + line for line in blocks[i].strip().split("\n")]
    return "\n".join(lines) + "\n"


GLASS_BELLS = """\\ bell: random degree 0..9 of colour 10 (minor pentatonic) over root C3
10 RND 10 COLOUR C3 + PITCH !
6000 RND 4000 + FMAMT !
1 GATE !
"""

ACID_LINE = """\\ step counter in P0; the pattern is in S8..S15 (semitones)
P0 @ DUP 1 + 8 MOD P0 !
DUP S8 + @ ST C2 + PITCH !
\\ accent mask 0x92: shift it right by the step, keep bit 0
0x92 SWAP SHR 1 AND
DUP 14 SHL 12000 + CUTOFF !
13 SHL 6000 + REL !
1 GATE !
"""
ACID_SETUP = "\\ setup: the pattern in semitones above C2\n0 S8 !  0 S9 !  12 S10 !  0 S11 !  3 S12 !  7 S13 !  0 S14 !  10 S15 !\n"
# FEZ's example patch Acid Line, without the block that changes the pattern now and then
ACID = dict(name="Acid Line", pulsers={0: 450}, routes=["ENV CUTOFF 20000", "ENV FOLD 12000"],
            regs=dict(FOLD=18000, CUTOFF=12000, ATK=202, REL=6000, DLYTIME=345, DLYFB=12000, DLYMIX=5000,
                      BP0=1, S10=12, S12=3, S13=7, S15=10),
            blocks={0: ACID_LINE, 9: ACID_SETUP})
# A patch whose block 0 only counts, for the others to follow
COUNTED = dict(name="Clockwork", pulsers={0: 240}, regs=dict(BP0=1, BP1=1, BP2=1, CUTOFF=9000, REL=14000),
               blocks={0: "\\ the step, 0 to 15, for every block\nS0 @ 1 + 16 MOD S0 !\n",
                       2: "\\ the filter opens on the first step\nS0 @ 0 = 20000 * 9000 + CUTOFF !\n"})


# ---------------------------------------------------------------- the checks, one for each case

def check_pentatonic(r, src):
    p = wrote(r, "PITCH")
    return first_problem(
        every_run_plays(r),
        in_scale(r, [0, 3, 5, 7, 10], "C minor pentatonic"),
        p and not (C3 - 64 <= p["min"] and p["max"] <= C3 + 24 * SEMITONE + 64) and f"notes outside C3..C5: {p['min']}..{p['max']}",
        p and len(p["values"]) < 5 and f"only {len(p['values'])} different notes: not much of a random choice")


def check_quarter(r, src):
    played = runs_with(r, "GATE")
    if r["gates"] != r["runs"] // 4:
        return f"played on {r['gates']} of {r['runs']} runs, not one in four"
    gaps = {b - a for a, b in zip(played, played[1:])}
    return None if gaps == {4} else f"played on runs {played[:8]}...: not evenly every fourth"


def check_octave_down(r, src):
    p, fm = wrote(r, "PITCH"), wrote(r, "FMAMT")
    return first_problem(
        every_run_plays(r),
        not p and "never set PITCH",
        p and not (C3 - 12 * SEMITONE - 64 <= p["min"] and p["max"] <= C4 + 64) and f"notes {p['min']}..{p['max']}, not C2..C4",
        in_scale(r, [0, 3, 5, 7, 10], "the same pentatonic scale"),
        not (fm and fm["min"] >= 4000 and fm["max"] <= 9999) and "the FM depth no longer varies from 4000 to 9999 as it did")


def check_half(r, src):
    return None if 20 <= r["gates"] <= 44 else f"played on {r['gates']} of {r['runs']} runs: not about half"


def check_env_route(r, src):
    w = route(r, "ENV", "CUTOFF")
    if w is None:
        return f"no route from ENV to CUTOFF (routes: {r['routes']})"
    return None if 12000 <= w <= 20000 else f"ENV to CUTOFF at {w}, not about half (16384)"


def check_arpeggio(r, src):
    seq = [round((p - C3) / SEMITONE) for p in series(r, "PITCH")]
    ups = any(b > a for a, b in zip(seq, seq[1:]))
    downs = any(b < a for a, b in zip(seq, seq[1:]))
    return first_problem(
        every_run_plays(r),
        in_scale(r, [0, 4, 7], "C, E and G"),
        len(set(seq)) < 4 and f"only {len(set(seq))} different notes ({sorted(set(seq))} semitones above C3); C E G C is four",
        not (ups and downs) and f"does not go up and then down: {seq[:12]}")


def check_climb(r, src):
    seq = series(r, "PITCH")
    if not seq:
        return "never set PITCH"
    if abs(seq[0] - C3) > 64:
        return f"starts at {seq[0]}, not C3 ({C3})"
    for a, b in zip(seq, seq[1:]):
        if b - a != SEMITONE and abs(b - C3) > 64:
            return f"from {a} to {b}: neither a semitone up nor back to C3"
    top = max(seq)
    if top not in (C4 - SEMITONE, C4):
        return f"the highest note is {top}: it should reach B3 or C4 before going back"
    return None if seq.count(seq[0]) > 1 else "never went back to C3 in the first 32 runs"


def check_longer_high(r, src):
    pairs = [(run["PITCH"], run["REL"]) for run in r["trace"] if "PITCH" in run and "REL" in run]
    if len(pairs) < 16:
        return f"set PITCH and REL together on only {len(pairs)} of the first {TRACE} runs"
    # Do higher notes get longer releases? Count the pairs of runs where pitch and release move the same way.
    agree = disagree = 0
    for i in range(len(pairs)):
        for j in range(i + 1, len(pairs)):
            dp, dr = pairs[j][0] - pairs[i][0], pairs[j][1] - pairs[i][1]
            if dp and dr:
                agree += (dp > 0) == (dr > 0)
                disagree += (dp > 0) != (dr > 0)
    if agree + disagree == 0:
        return "the release never changes"
    return None if agree > 3 * disagree else f"the release does not follow the pitch ({agree} pairs agree, {disagree} not)"


def check_misheard(r, src):
    cut, drive = wrote(r, "CUTOFF"), wrote(r, "DRIVE")
    return first_problem(
        not cut and "never set CUTOFF",
        cut and not 12000 <= cut["max"] <= 20000 and f"CUTOFF {cut['max']}: not about half way (16384)",
        not drive and "never set DRIVE (\"dry of\" was DRIVE, misheard)",
        drive and drive["max"] < 28000 and f"DRIVE {drive['max']}: not right up")


def check_accents(r, src):
    accented = {i % 8 for i, run in enumerate(r["trace"]) if run.get("CUTOFF", 0) > 20000}
    if accented in ({2, 6}, {1, 5}):      # steps two and six counted from 0, as the block's own comment does, or from 1
        return every_run_plays(r)
    return f"accents on steps {sorted(accented)} (counted from 0), not two and six"


def check_crowded(r, src):
    if wrote(r, "CASTEP"):
        return "steps the automaton too, which nobody asked for"
    rows = series(r, "CAROW")
    if not rows:
        return "never wrote CAROW: the crowded row (15 cells) was not cleared"
    if bin(rows[0] & 0xFFFF).count("1") != 1:
        return f"cleared to {rows[0]:#06x}, not a single cell"
    return None if len(rows) == 1 else f"wrote CAROW on {len(rows)} runs: it should leave the row alone once it is not crowded"


def check_lorenz_minor(r, src):
    qon = wrote(r, "QON")
    if qon and qon["max"] > 0:          # FEZ's own quantiser does the scale: that is right too
        return every_run_plays(r)
    return first_problem(every_run_plays(r), in_scale(r, [9, 11, 0, 2, 4, 5, 7], "A minor"),
                         not wrote(r, "PITCH") and "never set PITCH")


def check_also_filter(r, src):
    cut = wrote(r, "CUTOFF")
    return first_problem(
        every_run_plays(r),
        in_scale(r, [0, 3, 5, 7, 10], "the same pentatonic scale"),
        not wrote(r, "FMAMT") and "the FM depth is no longer set",
        not cut and "never set CUTOFF",
        cut and cut["max"] - cut["min"] < 2000 and f"the cutoff hardly varies ({cut['min']}..{cut['max']})",
        "\\" not in src and "the block's comments are gone")


def check_lfo_down(r, src):
    w = route(r, "LFO", "CUTOFF")
    if w is None:
        return f"no route from LFO to CUTOFF (routes: {r['routes']})"
    return None if w <= -12000 else f"LFO to CUTOFF at {w}: not a strong negative weight"


# The checks for the requests that lean on the rest of the patch

def left_alone(r, *names):
    """None if the block wrote none of these registers, which other blocks use."""
    hit = [n for n in names if wrote(r, n)]
    return f"wrote {', '.join(hit)}, which another block keeps" if hit else None


def check_shared_counter(r, src):
    return first_problem(left_alone(r, "S0"), "S0" not in src.upper() and "does not follow the counter, S0", check_quarter(r, src))


def mod_voice_tune(r):
    """The pitches the block plays on the mod voice, run by run, or [] if it leaves that voice silent (its level is 0 in these
    patches, so the block must raise it, or route something to it)."""
    level = wrote(r, "MDLVL")
    heard = (level and level["max"] > 0) or any(dst == "MDLVL" and w > 0 for _, dst, w in r["routes"])
    return series(r, "MDPITCH") if heard else []


def check_pattern_up(r, src):
    # On the main voice or the mod voice, on every run or only some: they did not say, and the bass is on the main voice.
    notes = set(mod_voice_tune(r)) or (set(series(r, "PITCH")) if r["gates"] else set())
    allowed = {C3 + n * SEMITONE for n in (0, 12, 3, 7, 10)}       # the pattern's notes, an octave over C2
    return first_problem(
        left_alone(r, *[f"S{i}" for i in range(8, 16)]),
        not notes and "plays nothing",
        not notes <= allowed and f"notes that are not the pattern's, an octave up: {sorted(notes - allowed)}",
        len(notes) < 3 and f"only {len(notes)} different notes: not a random choice")


def check_own_notes(r, src):
    # The bass plays on the main voice on every run of this block too, so it stays as it is only if this is on the mod voice.
    seq = [round(p / SEMITONE) % 12 for p in mod_voice_tune(r)]
    turn = [0, 3, 7, 10]
    start = turn.index(seq[0]) if seq and seq[0] in turn else 0
    return first_problem(
        left_alone(r, "PITCH", *[f"S{i}" for i in range(8, 16)]),
        len(seq) < TRACE and f"played on {len(seq)} of the first {TRACE} runs, not every one",
        seq != [turn[(start + i) % 4] for i in range(len(seq))] and f"not C, E flat, G, B flat in turn: {seq[:8]}")


def check_cutoff_now(r, src):
    seq = series(r, "CUTOFF")
    evens, odds = set(seq[0::2]), set(seq[1::2])
    return first_problem(
        len(seq) < TRACE and f"set CUTOFF on {len(seq)} of the first {TRACE} runs: it would stay open on the rest",
        (len(evens) != 1 or len(odds) != 1) and f"does not go to and fro between two values: {seq[:8]}",
        min(evens | odds, default=0) != 7000 and f"the lower value is {min(evens | odds, default=0)}, not 7000, where it is now",
        max(evens | odds, default=0) < 10000 and "hardly opens")


def check_turned_route(r, src):
    w = route(r, "ENV", "CUTOFF")
    return None if w == -12000 else f"ENV to CUTOFF at {w}, not -12000: the same amount the other way"


def check_twice_as_fast(r, src):
    rate = wrote(r, "PRATE2")
    return first_problem(
        left_alone(r, "PRATE0", "PRATE1", "PRATE3"),
        not rate and "never set PRATE2, the rate of the pulser that runs it",
        rate and rate["values"] != [180] and f"PRATE2 became {rate['values'][:6]}, not 180",
        every_run_plays(r))


# ---------------------------------------------------------------- the cases

CASES = [
    dict(name="pentatonic",
         request="play a random note from C minor pentatonic somewhere between C3 and C5 every time",
         reference="\\ random note, C minor pentatonic, C3 to C5\n10 RND 10 COLOUR C3 + PITCH !\n1 GATE !\n",
         check=check_pentatonic),
    dict(name="quarter",
         request="only play every fourth time and stay quiet the rest",
         block="C4 PITCH !\n1 GATE !\n",
         reference="\\ C4, one run in four\nCTR @ 4 MOD 0 = 1 JZ\nC4 PITCH !\n1 GATE !\n1 L\n",
         check=check_quarter),
    dict(name="octave-down",
         request="make the bells an octave lower",
         block=GLASS_BELLS,
         reference=GLASS_BELLS.replace("over root C3", "over root C2").replace("C3 + PITCH", "C2 + PITCH"),
         check=check_octave_down),
    dict(name="half",
         request="make it play only about half the time, at random",
         block="C3 PITCH !\n1 GATE !\n",
         reference="\\ C3, half the time\n2 RND 1 JZ\nC3 PITCH !\n1 GATE !\n1 L\n",
         check=check_half),
    dict(name="env-route",
         request="send the envelope to the cut off at about half strength",
         reference="\\ the envelope opens the cutoff\nENV CUTOFF .5 ROUTE\n",
         check=check_env_route),
    dict(name="arpeggio",
         request="step through C E G and the C above, one note each time, going up and then back down, starting on C3",
         reference=("\\ C E G C up and down from C3\n0 S0 !  4 S1 !  7 S2 !  12 S3 !\nP0 @ DUP 1 + 6 MOD P0 !\n"
                    "DUP 3 > 1 JZ  6 SWAP -  1 L\nS0 + @ ST C3 + PITCH !\n1 GATE !\n"),
         # Haiku's, 6 Dec 2026: the step sequencer plays the notes, clocked once a run
         also=["\\ walk C3 E3 G3 C4 and back down, one note per run\nCTR @ 0 = 1 JZ\n"
               "C3 SQ0 !  E3 SQ1 !  G3 SQ2 !  C4 SQ3 !  G3 SQ4 !  E3 SQ5 !\n6 SQLEN !\n3 SQDRV !\n5 SQSTEP !\n1 L\n1 SQCLK !\n"],
         check=check_arpeggio),
    dict(name="climb",
         request="raise the pitch by one semitone each time starting at C3 and go back to C3 after an octave",
         reference="\\ climb a semitone a run, C3 to B3\nP0 @ DUP 1 + 12 MOD P0 !\nST C3 + PITCH !\n1 GATE !\n",
         check=check_climb),
    dict(name="longer-high",
         request="make the higher notes ring longer",
         block="12 RND ST C3 + PITCH !\n1 GATE !\n",
         reference="\\ random note; higher rings longer\n12 RND ST C3 + DUP PITCH !\nC3 - 2 * 4000 + REL !\n1 GATE !\n",
         check=check_longer_high),
    dict(name="misheard",
         request="set the cut off to about half way and turn the dry of right up",
         reference="\\ filter half open, drive full\n.5 CUTOFF !\n32767 DRIVE !\n",
         check=check_misheard),
    dict(name="accents",
         request="move the accents to steps two and six",
         block=ACID_LINE, patch=ACID,
         reference=ACID_LINE.replace("0x92", "0x44"),
         check=check_accents),
    dict(name="crowded",
         request="if the automaton gets crowded, more than ten cells alive, clear it and plant a single cell in the middle",
         patch=dict(ca="ca 30 32767 0 4"),
         reference="\\ crowded: back to one cell\nCACOUNT @ 10 > 1 JZ  0x0100 CAROW !  1 L\n",
         check=check_crowded),
    dict(name="lorenz-minor",
         request="play the lorenz x as a note in A minor every time",
         reference=("\\ Lorenz X as a note of A minor\nLZX @ 4096 / 8 + 0 MAX 2 SCALE A3 + PITCH !\n1 GATE !\n"),
         check=check_lorenz_minor),
    dict(name="also-filter",
         request="also open the filter a random amount on each note",
         block=GLASS_BELLS,
         reference=GLASS_BELLS + "8000 RND 14000 + CUTOFF !\n",
         check=check_also_filter),
    dict(name="lfo-down",
         request="make the L F O pull the cutoff down instead of up, fairly strongly",
         block="\\ the LFO sways the cutoff\nLFO CUTOFF 4000 ROUTE\n",
         reference="\\ the LFO pulls the cutoff down\nLFO CUTOFF 20000 NEG ROUTE\n",
         check=check_lfo_down),

    # What these ask for cannot be known from the block alone: the rest of the patch says it.
    dict(name="shared-counter",
         request="play a low C on every fourth step of the counter",
         patch=COUNTED, number=1,
         reference="\\ low C on every fourth step\nS0 @ 4 MOD 0 = 1 JZ\nC2 PITCH !\n1 GATE !\n1 L\n",
         check=check_shared_counter),
    dict(name="pattern-up",
         request="play random notes out of the bass pattern an octave higher",
         patch=dict(ACID, regs=dict(ACID["regs"], BP1=1)), number=1,
         reference="\\ a random note of the pattern, an octave up\n8 RND S8 + @ ST C3 + PITCH !\n1 GATE !\n",
         # Opus's, 7 Dec 2026: on the mod voice, or only now and then, so that the bass is still heard
         also=["8 RND S8 + @ ST C3 + MDPITCH !\n30000 MDWAVE !\n12000 MDLVL !\n",
               "25 P 1 JZ\n  8 RND S8 + @ ST C3 + PITCH !\n  1 GATE !\n1 L\n"],
         check=check_pattern_up),
    dict(name="own-notes",
         request="step through C, E flat, G and B flat, one note each time, and keep the bass line as it is",
         patch=dict(ACID, regs=dict(ACID["regs"], BP1=1)), number=1,
         reference="\\ C Eb G Bb in turn, on the mod voice\n0 P0 !  3 P1 !  7 P2 !  10 P3 !\nCTR @ 4 MOD P0 + @ ST C3 + MDPITCH !\n12000 MDLVL !\n",
         check=check_own_notes),
    dict(name="cutoff-now",
         request="open the filter a good bit more on every other note and put it back where it is now on the rest",
         block="C3 PITCH !\n1 GATE !\n", patch=dict(regs=dict(CUTOFF=7000)),
         reference="\\ the filter opens on every other note\nC3 PITCH !\nCTR @ 2 MOD 9000 * 7000 + CUTOFF !\n1 GATE !\n",
         check=check_cutoff_now),
    dict(name="turned-route",
         request="make the envelope close the filter instead of opening it, by the same amount",
         patch=dict(routes=["ENV CUTOFF 12000", "LFO FOLD 5000"], regs=dict(CUTOFF=20000)),
         reference="\\ the envelope closes the filter\nENV CUTOFF 12000 NEG ROUTE\n",
         check=check_turned_route),
    dict(name="twice-as-fast",
         request="make this one go twice as fast",
         block="12 RND ST C3 + PITCH !\n1 GATE !\n", number=4,
         patch=dict(pulsers={0: 120, 2: 90}, regs=dict(BP0=1, BP4=4), blocks={0: "8000 RND 9000 + CUTOFF !\n"}),
         reference="\\ random notes, at 180 a minute\n180 PRATE2 !\n12 RND ST C3 + PITCH !\n1 GATE !\n",
         check=check_twice_as_fast),
]
