"""The test cases for patchwriter: things a player might say, and how to tell whether the changes that come back do it.

Each case has:
  request    what the player says, as speech recognition might write it down (some on purpose with names misheard)
  patch      the patch they say it about, as patch_file takes it
  chosen     the block they have in front of them (default 0)
  reference  changes of ours that do what was asked: `eval.py --reference` checks the checks against these, with no
             model and no API key, so a check that is wrong is found before it marks a model down
  also       other right answers, done another way, which the check must pass too (some are from a model)
  check      a function given the patch as it plays with the changes in, and as it played before (both a Playing, below);
             it returns None if it does what was asked, or a sentence saying what is wrong

The checks go by what is heard: the notes and when they sound, and the registers as they go. They never look at how it was
done, since there are many ways: a register set or written by a block, a new block or an old one, the sequencer or code.
Each one allows what a musician would accept, no more.

PERFORMANCE, at the end, is a script: eight requests, each about the patch the one before left behind. After each, the checks
of all of them so far must pass, so a new part that breaks an old one is found.

None of these is copied from FEZ's manual: the model is given the manual, so a case whose answer is printed there would
test only whether it can copy.

Pitches: 256 to a semitone, C4 is 15360 (so C3 is 12288). FEZ's colours are tuned justly, so a note of a scale may be a
little off the equal-tempered semitone; checks round to the nearest semitone.
"""

from patchwriter import PATCH_HEADER

SEMITONE = 256
C3, C4 = 12288, 15360
SECONDS = 32              # how long each patch plays for its check
SIXTEENTH = 60000 / 138 / 4           # milliseconds, at the performance's 138 beats a minute


# ---------------------------------------------------------------- what is heard

class Playing:
    """What build/fez-play reports (fez_play.c), easier to ask about. `steps` has a dict for each moment something happened:
    ms, pulsers (a bit for each that fired), gates (notes started on the main voice) and regs, every register as it was then,
    `heard` is the registers routes go to, as the voice has them (with what the routes add), at every tick one changes."""

    def __init__(self, report):
        self.start, self.pulsers, self.patch = report["start"], report["pulsers"], report["patch"]
        self.routes = {(src, dst): w for src, dst, w in report["routes"]}
        self.steps, regs = [], report["start"]
        for step in report["steps"]:
            regs = {**regs, **step["regs"]}
            self.steps.append({**step, "regs": regs})
        self.heard = report["heard"]                                      # [ms, {register: value}], as fez_play.c has it
        self.end = regs
        self.notes = [s for s in self.steps if s["gates"]]                 # the main voice's

    def pitches(self):
        return [n["regs"]["PITCH"] for n in self.notes]

    def beats(self, pulser=0):
        """The steps at which a pulser fired."""
        return [s for s in self.steps if s["pulsers"] >> pulser & 1]

    def series(self, name, pulser=0):
        """A register at each beat of a pulser."""
        return [s["regs"][name] for s in self.beats(pulser)]

    def sampled(self, name, every, offset, heard=False):
        """A register at even times, `every` ms apart: what it was set to by then. With `heard`, as the voice has it, with
        what the routes add (if no route goes to it, that is what was written)."""
        if heard and any(name in values for _, values in self.heard):
            changes = [(ms, values[name]) for ms, values in self.heard if name in values]
        else:
            changes = [(s["ms"], s["regs"][name]) for s in self.steps]
        out, i, value, ms = [], 0, self.start[name], offset
        while ms < SECONDS * 1000:
            while i < len(changes) and changes[i][0] <= ms:
                value = changes[i][1]
                i += 1
            out.append(value)
            ms += every
        return out

    def lead(self):
        """The pitches of the mod voice, each time pulser 0 fires, or [] if that voice is silent."""
        heard = any(v > 0 for v in self.series("MDLVL")) or any(dst == "MDLVL" and w > 0 for (_, dst), w in self.routes.items())
        return self.series("MDPITCH") if heard else []


def pitch_class(p):
    """0 for any C, 1 for C#, ... 11 for B, to the nearest semitone."""
    return round(p / SEMITONE) % 12


def first_problem(*problems):
    return next((p for p in problems if p), None)


def every_beat_plays(p, pulser=0):
    n, beats = len(p.notes), len(p.beats(pulser))
    return None if n and n == beats else f"{n} notes in {beats} beats, not one on each"


def in_scale(p, classes, what):
    if not p.notes:
        return "plays no notes"
    off = sorted({pitch_class(v) for v in p.pitches()} - set(classes))
    return f"notes outside {what}: pitch classes {off}" if off else None


def same(p, before, *names):
    """None if these registers go exactly as they did before: they belong to a part that was to be left alone."""
    for name in names:
        n = min(len(p.beats()), len(before.beats()))
        if p.series(name)[:n] != before.series(name)[:n]:
            return f"{name} no longer goes as it did, and another part keeps it"
    return None


def mostly(flags, share=0.9):
    flags = list(flags)
    return bool(flags) and sum(flags) >= share * len(flags)


# ---------------------------------------------------------------- the patches the cases start from

def lines_of(number, source):
    """A block as a patch file, and changes, have it."""
    return f"block {number}\n" + "".join(f"> {line}\n" for line in source.strip().split("\n"))


def patch_file(p):
    """A patch as FEZ saves one (patchfile.h), from: name, pulsers (the ones that are on, and their rates), regs, routes, ca,
    blocks. With nothing said, pulser 0 is on, twice a second, and runs block 0."""
    on = p.get("pulsers", {0: 120})
    lines = [PATCH_HEADER, "name " + p.get("name", "Untitled"), "level 16384"]
    lines += [f"pulser {i} on {int(i in on)} rate {on.get(i, 120)}" for i in range(4)]
    lines += [f"reg {name} {value}" for name, value in {"BP0": 1, **p.get("regs", {})}.items()]
    lines += [f"route {r}" for r in p.get("routes", [])] + [p.get("ca", "ca 30 10836 0 4"), "lz 8000 15291 4"]
    return "\n".join(lines) + "\n" + "".join(lines_of(i, src) for i, src in sorted(p.get("blocks", {}).items()))


BLANK = dict(name="(blank)", pulsers={}, regs=dict(BP0=0))

BELLS = """\\ bell: random degree 0..9 of colour 10 (minor pentatonic) over root C3
10 RND 10 COLOUR C3 + PITCH !
6000 RND 4000 + FMAMT !
1 GATE !"""
# FEZ's example patch Glass Bells, near enough
GLASS_BELLS = dict(name="Glass Bells", pulsers={0: 120}, routes=["ENV FOLD 12000", "ENV FMAMT 14000", "LFO CUTOFF 3000"],
                   regs=dict(FOLD=6000, CUTOFF=26000, REL=24000, DLYTIME=1290, DLYFB=18000, DLYMIX=12000), blocks={0: BELLS})

ACID_LINE = """\\ step counter in P0; the pattern is in S8..S15 (semitones)
P0 @ DUP 1 + 8 MOD P0 !
DUP S8 + @ ST C2 + PITCH !
\\ accent mask 0x92: shift it right by the step, keep bit 0
0x92 SWAP SHR 1 AND
DUP 14 SHL 12000 + CUTOFF !
13 SHL 6000 + REL !
1 GATE !"""
ACID_SETUP = "\\ setup: the pattern in semitones above C2\n0 S8 !  0 S9 !  12 S10 !  0 S11 !  3 S12 !  7 S13 !  0 S14 !  10 S15 !"
# FEZ's example patch Acid Line, without the block that changes the pattern now and then
ACID = dict(name="Acid Line", pulsers={0: 450}, routes=["ENV CUTOFF 20000", "ENV FOLD 12000"],
            regs=dict(FOLD=18000, ATK=202, REL=6000, DLYTIME=345, DLYFB=12000, DLYMIX=5000, S10=12, S12=3, S13=7, S15=10),
            blocks={0: ACID_LINE, 9: ACID_SETUP})
PATTERN = [f"S{i}" for i in range(8, 16)]

# Block 0 only counts, for the others to follow
COUNTED = dict(name="Clockwork", pulsers={0: 240}, regs=dict(BP2=1, CUTOFF=9000, REL=14000),
               blocks={0: "\\ the step, 0 to 15, for every block\nS0 @ 1 + 16 MOD S0 !",
                       2: "\\ the filter opens on the first step\nS0 @ 0 = 20000 * 9000 + CUTOFF !"})

LEAD = """\\ lead: a saw on the mod voice, up and down colour 10 over G4
30000 MDWAVE !  14000 MDLVL !
CTR @ 8 MOD DUP 8 SWAP - MIN
10 COLOUR G4 + MDPITCH !"""
TWO_PARTS = dict(ACID, regs=dict(ACID["regs"], BP1=1), blocks={**ACID["blocks"], 1: LEAD})

# A kick and a bass in eighths: too coarse for a rhythm in sixteenths
EIGHTHS = dict(name="Eighths", pulsers={0: 276}, regs=dict(BP1=1), blocks={1: LEAD, 0: """\\ kick on the beat, saw bass on the offbeat, at 138
CTR @ 2 MOD 1 JNZ
C1 PITCH !  0 CXBLEND !  13000 REL !  1 GATE !
EXIT
1 L
G1 PITCH !  30000 CXWAVE !  32767 CXBLEND !  8000 REL !  1 GATE !"""})


# ---------------------------------------------------------------- the checks, one for each case

PENTATONIC = [0, 3, 5, 7, 10]


def check_pentatonic(p, before):
    if not p.notes:
        return "plays no notes"
    notes = p.pitches()
    return first_problem(
        every_beat_plays(p), in_scale(p, PENTATONIC, "C minor pentatonic"),
        not (C3 - 64 <= min(notes) and max(notes) <= C3 + 24 * SEMITONE + 64) and f"notes outside C3..C5: {min(notes)}..{max(notes)}",
        len(set(notes)) < 5 and f"only {len(set(notes))} different notes: not much of a random choice")


def quarter(p, beats):
    """Notes evenly on one of every four beats (by the clock, so a pulser four times slower is right too)?"""
    gap = 4 * (beats[1]["ms"] - beats[0]["ms"])
    gaps = [b["ms"] - a["ms"] for a, b in zip(p.notes, p.notes[1:])]
    return None if gaps and all(abs(g - gap) <= 10 for g in gaps) else f"notes {sorted(set(gaps))} ms apart, not every {gap}"


def check_quarter(p, before):
    return quarter(p, before.beats())


def check_octave_down(p, before):
    if not p.notes:
        return "plays no notes"
    depth = [n["regs"]["FMAMT"] for n in p.notes]
    return first_problem(
        every_beat_plays(p), in_scale(p, PENTATONIC, "the same pentatonic scale"),
        not (C3 - 12 * SEMITONE - 64 <= min(p.pitches()) and max(p.pitches()) <= C4 + 64) and f"notes {min(p.pitches())}..{max(p.pitches())}, not C2..C4",
        not (min(depth) >= 4000 and max(depth) <= 9999 and len(set(depth)) > 5) and "the FM depth no longer varies from 4000 to 9999 as it did")


def check_half(p, before):
    n = len(before.notes)
    return None if 0.3 * n <= len(p.notes) <= 0.7 * n else f"{len(p.notes)} notes where there were {n}: not about half"


def check_env_route(p, before):
    w = p.routes.get(("ENV", "CUTOFF"))
    return None if w and 12000 <= w <= 20000 else f"ENV to CUTOFF at {w}, not about half (16384)"


def check_arpeggio(p, before):
    seq = [round((v - C3) / SEMITONE) for v in p.pitches()]
    ups, downs = (any((b - a) * way > 0 for a, b in zip(seq, seq[1:])) for way in (1, -1))
    return first_problem(
        every_beat_plays(p), in_scale(p, [0, 4, 7], "C, E and G"),
        len(set(seq)) < 4 and f"only {len(set(seq))} different notes ({sorted(set(seq))} semitones above C3); C E G C is four",
        not (ups and downs) and f"does not go up and then down: {seq[:12]}")


def check_climb(p, before):
    seq = p.pitches()
    if not seq:
        return "plays no notes"
    if abs(seq[0] - C3) > 64:
        return f"starts at {seq[0]}, not C3 ({C3})"
    for a, b in zip(seq, seq[1:]):
        if b - a != SEMITONE and abs(b - C3) > 64:
            return f"from {a} to {b}: neither a semitone up nor back to C3"
    return None if max(seq) in (C4 - SEMITONE, C4) else f"the highest note is {max(seq)}: it should reach B3 or C4 before going back"


def check_longer_high(p, before):
    pairs = [(n["regs"]["PITCH"], n["regs"]["REL"]) for n in p.notes]
    # Do higher notes get longer releases? Count the pairs of notes where pitch and release move the same way.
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


def check_misheard(p, before):
    cut, drive = p.end["CUTOFF"], p.end["DRIVE"]
    return first_problem(not 12001 <= cut <= 20000 and f"CUTOFF {cut}: not about half way (16384)",
                         drive < 28000 and f"DRIVE {drive}: not right up (\"dry of\" was DRIVE, misheard)")


def check_accents(p, before):
    accented = {i % 8 for i, n in enumerate(p.notes) if n["regs"]["CUTOFF"] > 20000}
    if accented not in ({2, 6}, {1, 5}):      # steps two and six counted from 0, as the block's own comment does, or from 1
        return f"accents on steps {sorted(accented)} (counted from 0), not two and six"
    return None if p.pitches() == before.pitches() else "the notes have changed"


def check_crowded(p, before):
    cells = [bin(row & 0xFFFF).count("1") for row in p.series("CAROW")]
    left = [i for i, (a, b) in enumerate(zip(cells, cells[1:])) if a > 10 and b > 4]      # (one cell, after a step, is three)
    return first_problem(left and f"still crowded, {cells[left[0] + 1]} cells, the step after there were {cells[left[0]]}",
                         max(cells[1:], default=0) <= 4 and "never gets to grow: it is cleared all the time")


def check_lorenz_minor(p, before):
    if p.end["QON"]:          # FEZ's own quantiser does the scale: that is right too
        return every_beat_plays(p)
    return first_problem(every_beat_plays(p), in_scale(p, [9, 11, 0, 2, 4, 5, 7], "A minor"),
                         len(set(p.pitches())) < 3 and "hardly moves")


def check_also_filter(p, before):
    if not p.notes:
        return "plays no notes"
    cut, depth = ([n["regs"][name] for n in p.notes] for name in ("CUTOFF", "FMAMT"))
    return first_problem(
        every_beat_plays(p), in_scale(p, PENTATONIC, "the same pentatonic scale"),
        len(set(depth)) < 5 and "the FM depth no longer varies",
        (max(cut) - min(cut) < 2000 or len(set(cut)) < 5) and f"the cutoff hardly varies ({min(cut)}..{max(cut)})",
        "> \\" not in p.patch and "the block's comments are gone")


def check_lfo_down(p, before):
    w = p.routes.get(("LFO", "CUTOFF"), 0)
    return None if w <= -8000 else f"LFO to CUTOFF at {w}: not a strong negative weight (it was 4000)"


def check_shared_counter(p, before):
    return first_problem(same(p, before, "S0", "CUTOFF"), quarter(p, before.beats()),
                         any(pitch_class(v) != 0 or v > C3 for v in p.pitches()) and f"not a low C: {sorted(set(p.pitches()))}")


def check_pattern_up(p, before):
    # On the main voice or the mod voice, on every step or only some: they did not say, and the bass is on the main voice.
    up = {C3 + n * SEMITONE for n in (0, 12, 3, 7, 10)}       # the pattern's notes, an octave over C2
    main = p.pitches()
    new = set(p.lead()) or {a for a, b in zip(main, before.pitches()) if a != b}
    return first_problem(
        same(p, before, *PATTERN),
        not new and "plays nothing new",
        not new <= up and f"notes that are not the pattern's, an octave up: {sorted(new - up)}",
        len(new) < 3 and f"only {len(new)} different notes: not a random choice")


def check_own_notes(p, before):
    seq = [pitch_class(v) for v in p.lead()]
    turns = [k for k, _ in zip(seq, range(64))]
    tune = [a for a, b in zip(turns, [None] + turns) if a != b]             # (each note may be held for some steps)
    turn = [0, 3, 7, 10]
    start = turn.index(tune[0]) if tune and tune[0] in turn else 0
    return first_problem(
        same(p, before, *PATTERN), p.pitches() != before.pitches() and "the bass line has changed",
        (len(tune) < 8 or tune != [turn[(start + i) % 4] for i in range(len(tune))]) and f"not C, E flat, G, B flat in turn: {tune[:8]}")


def check_cutoff_now(p, before):
    if not p.notes:
        return "plays no notes"
    seq = [n["regs"]["CUTOFF"] for n in p.notes]
    evens, odds = set(seq[0::2]), set(seq[1::2])
    return first_problem(
        every_beat_plays(p),
        (len(evens) != 1 or len(odds) != 1) and f"does not go to and fro between two values: {seq[:8]}",
        min(evens | odds) != 7000 and f"the lower value is {min(evens | odds)}, not 7000, where it is now",
        max(evens | odds) < 10000 and "hardly opens")


def check_turned_route(p, before):
    w = p.routes.get(("ENV", "CUTOFF"))
    return first_problem(w != -12000 and f"ENV to CUTOFF at {w}, not -12000: the same amount the other way",
                         p.routes.get(("LFO", "FOLD")) != 5000 and "the other route has changed")


def check_twice_as_fast(p, before):
    n, was = len(p.notes), len(before.notes)
    return first_problem(abs(n - 2 * was) > 2 and f"{n} notes where there were {was}, not twice as many",
                         p.pulsers[0] != before.pulsers[0] and "the other pulser has changed")


def check_kick(p, before):
    return first_problem(not find_kicks(p) and "no note on every beat at 138", len(p.notes) > 80 and "more notes than the kick's",
                         not pitch_drops(p) and "the pitch does not drop")


def check_darker_slower(p, before):
    return first_problem(
        not p.notes and "plays nothing", in_scale(p, PENTATONIC, "the same pentatonic scale"),
        p.end["CUTOFF"] >= before.end["CUTOFF"] and f"CUTOFF {p.end['CUTOFF']}: no darker",
        len(p.notes) >= len(before.notes) and "no slower")


def check_fight(p, before):
    cut = set(p.series("CUTOFF")[1:])
    return first_problem(same(p, before, "S0"), not all(6000 <= v <= 10500 for v in cut) and f"the cutoff goes on to {sorted(cut)}, not about a quarter (8192)")


def check_unroute(p, before):
    return first_problem(p.routes.get(("LFO", "CUTOFF"), 0) and "the LFO still moves the cutoff",
                         any(p.routes.get(k) != w for k, w in before.routes.items() if k != ("LFO", "CUTOFF")) and "another route has changed",
                         not p.notes and "it no longer plays")


def check_mute_bass(p, before):
    return first_problem(len(p.notes) > 1 and f"the bass still plays: {len(p.notes)} notes", p.lead()[:64] != before.lead()[:64] and "the lead has changed")


def check_lorenz_fold(p, before):
    w = max((abs(p.routes.get((src, "FOLD"), 0)) for src in ("LZX", "LZY", "LZZ")), default=0)
    moved = len(set(p.series("FOLD"))) > 8                 # (or a block writes it)
    return first_problem(not (w >= 2000 or moved) and "the Lorenz does not move FOLD", p.pitches()[:20] != before.pitches()[:20] and "the notes have changed")


def check_finer(p, before):
    kicks = find_kicks(p)
    return first_problem(
        not kicks and "the kick is no longer on every beat",
        len(p.notes) != len(before.notes) and f"{len(p.notes)} notes on the main voice, where there were {len(before.notes)}",
        kicks and not tresillo(p, kicks[0]) and "the lead's level does not go three, three, two")   # (all three are worked out first)


# ---------------------------------------------------------------- hearing a performance

def find_kicks(p):
    """What may be a kick: each (ms, pitch) at which the same note starts and is played again on every beat at 138. (A bass that
    plays the same note in every beat looks like one too, so the performance's parts are listened for with each.)"""
    found = []
    by_ms = {n["ms"]: n["regs"]["PITCH"] for n in p.notes}
    for first in p.notes[:8]:
        pitch, beat, hits = first["regs"]["PITCH"], 0, []
        while (ms := first["ms"] + beat * 4 * SIXTEENTH) < SECONDS * 1000 - 100:
            hits.append(any(by_ms.get(m) == pitch for m in range(5 * int(ms / 5) - 30, 5 * int(ms / 5) + 35, 5)))
            beat += 1
        if mostly(hits, 0.97):
            found.append((first["ms"], pitch))
    return found


def pitch_drops(p):
    """Something bends the pitch down after a note starts: the envelope, through the matrix."""
    return any(dst == "PITCH" and w > 0 for (_, dst), w in p.routes.items()) or "PITCH" in "".join(
        line for line in p.patch.split("\n") if line.startswith(">") and "ROUTE" in line)


def placed(p, kick):
    """The notes that are not the kick's, each as (sixteenths since the first kick, pitch)."""
    out = []
    for n in p.notes:
        step = round((n["ms"] - kick[0]) / SIXTEENTH)
        if step >= 0 and step % 4:
            out.append((step, n["regs"]["PITCH"], n["regs"]))
    return out


def hear_kick(p, kick, after):
    return None             # (found already: see hear_all)


def hear_bass(p, kick, after):
    bass = placed(p, kick)
    beats = SECONDS * 1000 / SIXTEENTH / 4
    return first_problem(len(bass) < 0.9 * beats and "the gaps between the kicks are not filled",
                         not mostly(regs["CXWAVE"] > 21845 for _, _, regs in bass) and "the bass is not a saw",
                         after < 4 and not mostly(pitch_class(v) == 7 for _, v, _ in bass) and "the bass is not on G")


def hear_bounce(p, kick, after):
    bass = {step: v for step, v, _ in placed(p, kick)}
    jumps = [bass[s] - bass[s - 1] == 12 * SEMITONE for s in bass if s % 4 == 3 and s - 1 in bass]
    return None if mostly(jumps) else "the last step of the beat is not an octave above the one before"


def hear_chords(p, kick, after):
    bass = placed(p, kick)
    roots = [7, 3, 10, 5]                                 # G, E flat, B flat, F
    fits = [mostly(pitch_class(v) == roots[(step + 4 * k) // 16 % 4] for step, v, _ in bass) for k in range(16)]
    return None if any(fits) else "the bass does not go G, E flat, B flat, F, a bar each"


def hear_lead(p, kick, after):
    notes = {pitch_class(v) for v in p.lead()}
    return first_problem(not notes and "no lead on the mod voice", not notes <= {7, 10, 0, 2, 5} and f"the lead has notes that are not colour 10's on G: {sorted(notes)}",
                         len(notes) < 4 and f"the lead has only {len(notes)} different notes", max(p.series("MDWAVE")) < 24576 and "the lead is not a saw")


def tresillo(p, kick):
    """Does the mod voice's level, as heard, come on three, three and two sixteenths apart, over and over?"""
    level = p.sampled("MDLVL", SIXTEENTH, kick[0] + SIXTEENTH / 2, heard=True)
    on = [v > max(level) / 2 for v in level]
    starts = [i for i in range(1, len(on)) if on[i] and not on[i - 1]]
    gaps = [b - a for a, b in zip(starts, starts[1:])]
    return len(gaps) > 12 and any(mostly(g == [3, 3, 2][(i + k) % 3] for i, g in enumerate(gaps)) for k in range(3))


def hear_gate(p, kick, after):
    return None if tresillo(p, kick) else "the lead's level does not go three, three, two"


def hear_delay(p, kick, after):
    fb = p.sampled("DLYFB", SIXTEENTH, 4 * SIXTEENTH)
    high = [v > (max(fb) + min(fb)) / 2 for v in fb]
    return first_problem(not 870 <= p.end["DLYTIME"] <= 910 and f"DLYTIME {p.end['DLYTIME']}: not a dotted eighth at 138 (890)",
                         not 8500 <= p.end["DLYMIX"] <= 13500 and f"DLYMIX {p.end['DLYMIX']}: not about a third",
                         max(fb) - min(fb) < 5000 and "the feedback is never thrown up",
                         not 0.01 <= sum(high) / len(high) <= 0.3 and "the feedback is up for too much of the time")


def hear_riser(p, kick, after):
    fold = p.sampled("FOLD", SIXTEENTH, 4 * SIXTEENTH)
    falls = sum(b < a for a, b in zip(fold, fold[1:]))
    loops = len(fold) / 64
    return first_problem(not (13000 <= max(fold) <= 18000 and min(fold) <= 1500) and f"FOLD goes from {min(fold)} to {max(fold)}, not from nothing to half",
                         not loops - 1.5 <= falls <= loops + 1.5 and f"FOLD falls {falls} times in {loops:.1f} loops of four bars, not once in each")


# ---------------------------------------------------------------- the cases

ARP_NOTES = "C3 SQ0 !  E3 SQ1 !  G3 SQ2 !  C4 SQ3 !  G3 SQ4 !  E3 SQ5 !"

CASES = [
    dict(name="pentatonic",
         request="play a random note from C minor pentatonic somewhere between C3 and C5 every time", patch={},
         reference=lines_of(0, "\\ random note, C minor pentatonic, C3 to C5\n10 RND 10 COLOUR C3 + PITCH !\n1 GATE !"),
         check=check_pentatonic),
    dict(name="quarter",
         request="only play every fourth time and stay quiet the rest", patch=dict(blocks={0: "C4 PITCH !\n1 GATE !"}),
         reference=lines_of(0, "\\ C4, one run in four\nCTR @ 4 MOD 0 = 1 JZ\nC4 PITCH !\n1 GATE !\n1 L"),
         also=["pulser 0 on 1 rate 30\n"],
         check=check_quarter),
    dict(name="octave-down",
         request="make the bells an octave lower", patch=GLASS_BELLS,
         reference=lines_of(0, BELLS.replace("C3", "C2")),
         check=check_octave_down),
    dict(name="half",
         request="make it play only about half the time, at random", patch=dict(blocks={0: "C3 PITCH !\n1 GATE !"}),
         reference=lines_of(0, "\\ C3, half the time\n2 RND 1 JZ\nC3 PITCH !\n1 GATE !\n1 L"),
         check=check_half),
    dict(name="env-route",
         request="send the envelope to the cut off at about half strength", patch=GLASS_BELLS,
         reference="route ENV CUTOFF 16384\n",
         check=check_env_route),
    dict(name="arpeggio",
         request="step through C E G and the C above, one note each time, going up and then back down, starting on C3", patch={},
         reference=lines_of(0, "\\ C E G C up and down from C3\n0 S0 !  4 S1 !  7 S2 !  12 S3 !\nP0 @ DUP 1 + 6 MOD P0 !\n"
                               "DUP 3 > 1 JZ  6 SWAP -  1 L\nS0 + @ ST C3 + PITCH !\n1 GATE !"),
         # the step sequencer plays the notes, clocked by the block, or by the pulser with no code at all
         also=[lines_of(0, ARP_NOTES + "\n6 SQLEN !\n3 SQDRV !\n1 SQCLK !"),
               "reg SQ0 C3\nreg SQ1 E3\nreg SQ2 G3\nreg SQ3 C4\nreg SQ4 G3\nreg SQ5 E3\nreg SQLEN 6\nreg SQDRV 3\nreg SQPUL 1\n"],
         check=check_arpeggio),
    dict(name="climb",
         request="raise the pitch by one semitone each time starting at C3 and go back to C3 after an octave", patch={},
         reference=lines_of(0, "\\ climb a semitone a run, C3 to B3\nP0 @ DUP 1 + 12 MOD P0 !\nST C3 + PITCH !\n1 GATE !"),
         check=check_climb),
    dict(name="longer-high",
         request="make the higher notes ring longer", patch=dict(blocks={0: "12 RND ST C3 + PITCH !\n1 GATE !"}),
         reference=lines_of(0, "\\ random note; higher rings longer\n12 RND ST C3 + DUP PITCH !\nC3 - 2 * 4000 + REL !\n1 GATE !"),
         check=check_longer_high),
    dict(name="misheard",
         request="set the cut off to about half way and turn the dry of right up", patch=dict(blocks={0: "C3 PITCH !\n1 GATE !"}),
         reference="reg CUTOFF 16384\nreg DRIVE 32767\n",
         also=[lines_of(1, ".5 CUTOFF !\n32767 DRIVE !") + "reg BP1 1\n"],
         check=check_misheard),
    dict(name="accents",
         request="move the accents to steps two and six", patch=ACID,
         reference=lines_of(0, ACID_LINE.replace("0x92", "0x44")),
         check=check_accents),
    dict(name="crowded",
         request="if the automaton gets crowded, more than ten cells alive, clear it and plant a single cell in the middle",
         patch=dict(ca="ca 30 32767 0 4", regs=dict(BP1=1), blocks={1: "\\ the automaton steps\n1 CASTEP !"}),
         reference=lines_of(0, "\\ crowded: back to one cell\nCACOUNT @ 10 > 1 JZ  0x0100 CAROW !  1 L"),
         also=[lines_of(1, "1 CASTEP !\nCACOUNT @ 10 > 1 JZ  0x0100 CAROW !  1 L")],
         check=check_crowded),
    dict(name="lorenz-minor",
         request="play the lorenz x as a note in A minor every time", patch={},
         reference=lines_of(0, "\\ Lorenz X as a note of A minor\nLZX @ 4096 / 8 + 0 MAX 0x05 SCALE A3 + PITCH !\n1 GATE !"),
         check=check_lorenz_minor),
    dict(name="also-filter",
         request="also open the filter a random amount on each note", patch=GLASS_BELLS,
         reference=lines_of(0, BELLS + "\n8000 RND 14000 + CUTOFF !"),
         check=check_also_filter),
    dict(name="lfo-down",
         request="make the L F O pull the cutoff down instead of up, fairly strongly",
         patch=dict(routes=["LFO CUTOFF 4000"], blocks={0: "C3 PITCH !\n1 GATE !"}),
         reference="route LFO CUTOFF -20000\n",
         check=check_lfo_down),

    # What these ask for cannot be known from the chosen block alone: the rest of the patch says it.
    dict(name="shared-counter", chosen=1,
         request="play a low C on every fourth step of the counter", patch=COUNTED,
         reference="reg BP1 1\n" + lines_of(1, "\\ low C on every fourth step\nS0 @ 4 MOD 0 = 1 JZ\nC2 PITCH !\n1 GATE !\n1 L"),
         check=check_shared_counter),
    dict(name="pattern-up", chosen=1,
         request="play random notes out of the bass pattern an octave higher", patch=ACID,
         reference="reg BP1 1\n" + lines_of(1, "\\ a random note of the pattern, an octave up\n8 RND S8 + @ ST C3 + PITCH !\n1 GATE !"),
         # Opus's, 7 Dec 2026: on the mod voice, or only now and then, so that the bass is still heard
         also=["reg BP1 1\nreg MDWAVE 30000\nreg MDLVL 12000\n" + lines_of(1, "8 RND S8 + @ ST C3 + MDPITCH !"),
               "reg BP1 1\n" + lines_of(1, "25 P 1 JZ\n  8 RND S8 + @ ST C3 + PITCH !\n  1 GATE !\n1 L")],
         check=check_pattern_up),
    dict(name="own-notes", chosen=1,
         request="step through C, E flat, G and B flat, one note each time, and keep the bass line as it is", patch=ACID,
         reference="reg BP1 1\nreg MDLVL 12000\n" + lines_of(1, "\\ C Eb G Bb in turn, on the mod voice\n0 P0 !  3 P1 !  7 P2 !  10 P3 !\nCTR @ 4 MOD P0 + @ ST C3 + MDPITCH !"),
         check=check_own_notes),
    dict(name="cutoff-now",
         request="open the filter a good bit more on every other note and put it back where it is now on the rest",
         patch=dict(regs=dict(CUTOFF=7000), blocks={0: "C3 PITCH !\n1 GATE !"}),
         reference=lines_of(0, "\\ the filter opens on every other note\nC3 PITCH !\nCTR @ 2 MOD 9000 * 7000 + CUTOFF !\n1 GATE !"),
         check=check_cutoff_now),
    dict(name="turned-route",
         request="make the envelope close the filter instead of opening it, by the same amount",
         patch=dict(routes=["ENV CUTOFF 12000", "LFO FOLD 5000"], regs=dict(CUTOFF=20000), blocks={0: "C3 PITCH !\n1 GATE !"}),
         reference="route ENV CUTOFF -12000\n",
         check=check_turned_route),
    dict(name="twice-as-fast", chosen=4,
         request="make this one go twice as fast",
         patch=dict(pulsers={0: 120, 2: 90}, regs=dict(BP4=4), blocks={0: "8000 RND 9000 + CUTOFF !", 4: "12 RND ST C3 + PITCH !\n1 GATE !"}),
         reference="pulser 2 on 1 rate 180\n",
         check=check_twice_as_fast),

    # And these need more than one block's code changed, or none.
    dict(name="kick",
         request="four on the floor kick at 138, with a fast pitch drop", patch=BLANK,
         reference="pulser 0 on 1 rate 138\nreg BP0 1\nreg REL 12000\nroute ENV PITCH 8000\n" + lines_of(0, "\\ kick\nC1 PITCH !\n1 GATE !"),
         check=check_kick),
    dict(name="darker-slower", chosen=3,
         request="make it darker and slower", patch=GLASS_BELLS,
         reference="reg CUTOFF 12000\npulser 0 on 1 rate 80\n",
         check=check_darker_slower),
    dict(name="fight",
         request="close the filter to about a quarter and keep it there", patch=COUNTED,
         reference="reg CUTOFF 8192\nremove block 2\n",
         also=[lines_of(2, "8192 CUTOFF !")],
         check=check_fight),
    dict(name="unroute",
         request="stop the L F O moving the filter", patch=GLASS_BELLS,
         reference="remove route LFO CUTOFF\n",
         check=check_unroute),
    dict(name="mute-bass", chosen=1,
         request="take the bass out for now and leave the lead", patch=TWO_PARTS,
         reference="reg BP0 0\n",
         check=check_mute_bass),
    dict(name="lorenz-fold",
         request="let the Lorenz move the wave folder", patch=GLASS_BELLS,
         reference="route LZX FOLD 9000\n",
         check=check_lorenz_fold),
    dict(name="finer", chosen=1,
         request="trance gate the lead with a tresillo: three, three, two in sixteenths, twice a bar", patch=EIGHTHS,
         reference="pulser 0 on 1 rate 552\n"
                   + lines_of(0, EIGHTHS["blocks"][0].replace("CTR @ 2 MOD 1 JNZ", "CTR @ 2 MOD 2 JNZ\nCTR @ 4 MOD 1 JNZ") + "\n2 L")
                   + lines_of(1, LEAD.replace("14000 MDLVL !", "0 14000 0x49 CTR @ 8 MOD SHR 1 AND ? MDLVL !").replace("CTR @ 8 MOD DUP", "CTR @ 2 / 8 MOD DUP")),
         check=check_finer),
]

# Josh's script, 7 Dec 2026, with what he worked out with Ada: each request is about the patch the one before left. `hear` is
# given the playing, the kick (see find_kicks) and how many requests there have been.
_KICK = """\\ kick on the beat; S0 counts the sixteenths of four bars, 0 to 63
CTR @ 64 MOD DUP S0 !
4 MOD 1 JNZ
  0 CXBLEND !  C1 PITCH !  13000 REL !  ENV PITCH 8000 ROUTE  1 GATE !
  EXIT
1 L"""
_BASS = "\n  30000 CXWAVE !  32767 CXBLEND !  7000 REL !  ENV PITCH 0 ROUTE\n  %s PITCH !  1 GATE !"
_UP = " 0 12 ST S0 @ 4 MOD 3 = ? +"
_LEAD = "\\ lead on the mod voice, a note an eighth\nS0 @ 2 / 8 MOD DUP 8 SWAP - MIN\n10 COLOUR G4 + MDPITCH !"

PERFORMANCE = [
    dict(request="four on the floor kick at 138, with a fast pitch drop", hear=hear_kick,
         reference="pulser 0 on 1 rate 552\nreg BP0 1\n" + lines_of(0, _KICK)),
    dict(request="fill the gaps with a short saw bass on low G", hear=hear_bass, reference=lines_of(0, _KICK + _BASS % "G1")),
    dict(request="make the bass bounce, last step of every beat up an octave", hear=hear_bounce, reference=lines_of(0, _KICK + _BASS % ("G1" + _UP))),
    dict(request="chord progression in G minor, one bar each: one, six, three, seven", hear=hear_chords,
         reference=lines_of(0, _KICK + _BASS % ("0x6250 S0 @ 16 / 4 * SHR 15 AND 0x05 SCALE G1 +" + _UP))),
    dict(request="add an eight note lead on the mod voice, a saw, in colour 10 on G. Make it climb and fall back.", hear=hear_lead,
         reference="reg BP1 1\nreg MDWAVE 30000\nreg MDLVL 14000\n" + lines_of(1, _LEAD)),
    dict(request="trance gate the lead with a tresillo: three, three, two in sixteenths, twice a bar", hear=hear_gate,
         reference=lines_of(1, _LEAD + "\n0 14000 0x49 S0 @ 8 MOD SHR 1 AND ? MDLVL !")),
    dict(request="dotted eighth delay, a third wet, medium feedback. Throw the feedback up at the end of every four bars.", hear=hear_delay,
         reference="reg DLYTIME 890\nreg DLYMIX 10900\nreg BP2 1\n" + lines_of(2, "\\ the feedback goes up on the last beat\n16000 29000 S0 @ 59 > ? DLYFB !")),
    dict(request="infinite riser: fold the wave a little more each step over the four bars, up to half, then start again", hear=hear_riser,
         reference="reg BP3 1\n" + lines_of(3, "\\ riser over the four bars\nS0 @ 256 * FOLD !")),
]


def hear_all(p, after):
    """What is wrong after that many requests of the performance: a list of (request, why), empty if every part is heard."""
    tries = [[(k + 1, why) for k in range(after) if (why := PERFORMANCE[k]["hear"](p, kick, after))] for kick in find_kicks(p)]
    return min(tries, key=len) if tries else [(1, "no kick on every beat at 138")]
