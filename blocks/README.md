# Writing blocks by voice: the helper, and the test bench

An experiment (Josh and Ada, 6 Dec 2026): in the headset, the player says what they want a block to do ("play a random
note from C minor every fourth time"), a model writes the block, FEZ checks it, and the player sees it and
says yes before it plays. The player says what they want to hear, never the code word by word (Josh, 6 Dec 2026).
Speech will be turned into text on this machine, by a local model such as whisper.cpp, never by a hosted service
(Josh, 6 Dec 2026). Only the text, the patch and FEZ's manual go to the model that writes the block. The whole patch goes, not the block alone, so
that the player need not explain it: "another block counts the steps in S15, so only read it" is there to see (Josh, 7 Dec 2026).

`nix run .#talk` is the whole thing, in the headset: src/talk.h says how it works there. This directory has the helper it
runs, and the test bench that came first, to find out whether a small model writes good blocks and whether it can be heard.

    helper.py       what fez-xr runs: sound in, Whisper, the block writer, a block out (test_helper.py tests it)
    prompt.py       FEZ's words, told to Whisper before it listens
    fez_block.c     build/fez-block: compiles a block with FEZ's own compiler, runs it 64 times on a quiet synth, with the rest
                    of its patch playing round it, and reports what it wrote, run by run (or FEZ's error) as one line of JSON
    blockwriter.py  one request: FEZ's manual, the patch, the block now and the request to the model; its block to fez-block; if
                    FEZ refuses it, FEZ's error back to the model for one more try
    cases.py        twenty requests, six of which only the rest of the patch can answer, each with a check of what the block does when it runs (not how it is written),
                    and a reference block of ours that passes it
    eval.py         every case through a model, scored, with a report of every block in results/
    speech.txt      the first fourteen of the requests as a person would say them, to read aloud (`fez-xr --record`, below)
    transcribe.py   what was recorded through whisper.cpp, on this machine, scored against the lines

## Running it

    nix develop .#blocks              # Python with Anthropic's SDK, FEZ, and FEZ's manual (FEZ_MANUAL)
    make blocks                       # build/fez-block
    python3 blocks/eval.py --reference                     # the checks against our own blocks: no model, no cost
    python3 blocks/blockwriter.py "make the bells an octave lower" --block some-block.fez
    python3 blocks/eval.py                                 # Haiku and Sonnet, every case once
    python3 blocks/eval.py --models haiku:medium,opus:low:fast --trials 3     # a model, how hard it thinks, and how (see eval.py)

`blockwriter.py` and `eval.py` call Anthropic's API, which needs a key: `ANTHROPIC_API_KEY` in the environment, or a
profile from `ant auth login`. Every case once costs about 2 cents on Haiku, 25 on Sonnet, 50 on Opus and
a dollar on Opus in its fast mode. `eval.py` prints
an estimate for each run, worked out from the tokens the API reports.

## What the scores mean

Each case comes out one of three ways: right first time; right after FEZ's complaint went back to the model (it did
not compile, or it faulted); or wrong. "Right" means FEZ ran the block and it did what was asked, by the case's check:
the notes in the scale asked for, one run in four played, a route of about the weight asked for. A check allows what a
musician would accept (steps counted from 0 or from 1, FEZ's quantiser or arithmetic for a scale), and
`eval.py --reference` makes sure our own block for each case passes, so a wrong check is found before it marks a
model down. The report beside the table has every block the model wrote, to read: a check sees what a block does, not
whether it is written as a person would want to read it.

Some requests are written as speech recognition might hear them, on purpose: "cut off", "dry of" for DRIVE, "L F O".

## The whole patch, and which model is quickest (7 Dec 2026)

Twenty cases, three times each, typed, one request at a time with the models taking turns (`results/2026-12-07-1506.md`). FEZ's
manual was in the API's cache, as it is in the headset after the first request. "Low" and "medium" are how hard the model thinks
(its effort); "no thinking" turns it off; "fast" is Opus's fast mode, at twice the price.

| | right, of 60 | median time | 9 in 10 under | a request |
|---|---|---|---|---|
| Haiku 5.5, low, no thinking | 37 | 1.8 s | 3.8 s | 0.1 cents |
| Haiku 5.5, low | 54 | 4.3 s | 9.7 s | 0.1 cents |
| Haiku 5.5, medium (what `#talk` used before) | 55 | 4.7 s | 11.1 s | 0.1 cents |
| Sonnet 5.5, low, no thinking | 46 | 2.0 s | 5.7 s | 0.8 cents |
| Sonnet 5.5, low | 56 | 1.9 s | 4.9 s | 0.8 cents |
| Sonnet 5.5, medium | 56 | 2.1 s | 6.8 s | 0.8 cents |
| Opus 5.5, low | 60 | 2.6 s | 6.8 s | 1.6 cents |
| Opus 5.5, medium | 58 | 3.7 s | 8.4 s | 1.8 cents |
| Opus 5.5, low, fast (what `#talk` uses: Josh, 7 Dec 2026) | 60 | 1.4 s | 2.7 s | 3.2 cents |

- **The bigger models are quicker**, since they think less before they answer: Haiku at medium wrote about 1000 tokens for a
  block, Opus at low about 270. Turning Haiku's thinking off makes it quick, and wrong four times in ten.
- A request costs more when the manual is not in the cache (the first, and any after five quiet minutes): about 0.6 cents on
  Haiku, 12 on Sonnet, 24 on Opus and 47 on Opus fast.
- **What the patch is worth**: the six cases that lean on it, with the block alone (`eval.py --no-patch`,
  `results/2026-12-07-1511.md`): Haiku at medium had 1 of 18 right and Opus at low none. With the patch, 16 and 18.
- **The table is not the reports' own.** Two of the new checks were wrong, and the blocks were scored again after they were mended.
  They wanted a tune played over a bass line on the main voice, which would have written over the bass; the better answers saw
  that and used the mod voice. The checks were mended after reading the answers, so a small difference (56 or 60) means little.
- Some of the wrong ones are matters of taste: "fairly strongly" as -8000 or -10000 (Haiku twice, Opus at medium twice), and an
  automaton that Haiku also set stepping, unasked, because nothing in the patch did (five times). One of Haiku's arpeggios
  would have played: it has pulser 0 clock the sequencer, which `fez-block` does not count as the block's notes.
- These are single requests. An eight-line performance script (kick, bass, chords, lead, trance gate, delay, riser, in four
  blocks), each line given the patch with the blocks before it, was typed through Opus low fast once: every block was accepted
  first time, in 1.8 to 4.8 s, and the later ones read block 0's step count without being told of it. Nobody has heard it yet,
  and none of this has been tried in the headset.

## The first results: the block alone (6 Dec 2026)

Fourteen cases, three times each, typed, not spoken:

| | right first time | wrong | mean time |
|---|---|---|---|
| Haiku 5.5, first run (`results/2026-12-06-2143.md`) | 40 of 42 | 2 | 4.8 s |
| Sonnet 5.5, first run (the same report) | 42 of 42 | 0 | 4.9 s |
| Haiku 5.5, second run (`results/2026-12-06-2147.md`) | 41 of 42 | 1 | 5.0 s |

- Every block compiled and ran without a fault, so the retry was never needed, and these runs say nothing about it.
- Between the runs the manual's text was mended: its example code had reached the models with extra spaces, and they
  copied them.
- The second report says 40. One arpeggio it calls wrong was right: it played through FEZ's step sequencer, which
  `fez-block` did not see then. The table has the score with that mended (all three rows were scored again).
- Less thinking is no quicker: at low effort Haiku took 4.9 s and had 39 of 42 (`results/2026-12-06-2247.md`), so it stays at
  medium.
- Haiku's wrong ones: once in each run, "fairly strongly" became an LFO weight of -8000, where the check wants -12000
  or beyond (a matter of taste); and in the first run, an arpeggio that set the sequencer to be clocked by pulser 0,
  whichever pulser runs the block, with C3 twice in a row where it comes round.

## Recording speech

In a performance FEZ plays loudly into the room (Josh, 6 Dec 2026), so speech recognition has to work through it:
turning FEZ down while the player talks would be heard. To find out how well it does, on the machine with the headset,
with its sound going to the speakers in the room:

    nix run github:nuketownada/fez-xr#record                      # every set: quiet, rhythm, drone
    nix run github:nuketownada/fez-xr#record -- drone             # one set
    nix run github:nuketownada/fez-xr#record -- all --mic Valve   # the microphone with "Valve" in its name, not the default

This is fez-xr in its recording mode (`src/speech.h`). It plays FEZ itself, a patch for each set (nothing, Acid Line,
Grainkrell), and shows each line of `speech.txt` on the panel. The right controller runs it: **A** starts a set, starts a
line and ends it; **B** starts a line again, or between lines goes back one. Each set begins with ten seconds of nobody
talking, for an echo canceller to learn how FEZ sounds in the room.

**The microphone is recorded all through a set, between the lines too**, as the panel says: a canceller goes on learning
while nobody talks. Each set is `mic.wav`, `fez.wav` (exactly what FEZ played, straight from the synth) and `lines.tsv`
(where each line is in both), in `fez-speech/` and the date and time, under the directory it was run in. They are
someone's voice and this repository is public, so they are never committed (`.gitignore` has them).

## How well it is heard (6 Dec 2026)

Josh read the fourteen lines on the headset's microphone with FEZ on overhead speakers. FEZ alone was about 10 dB under
Josh's voice at the microphone. The raw microphone went straight to Whisper, with no echo cancelling:

    python3 blocks/transcribe.py fez-speech/... --models tiny.en,base.en,small.en --out heard.json
    python3 blocks/eval.py --models claude-haiku-5-5 --heard heard.json:base.en:drone     # on to the block writer

| word errors (lines perfect, of 14) | quiet | rhythm | drone | a line, on the CPU |
|---|---|---|---|---|
| tiny.en | 0.6% (13) | 0.6% (13) | 2.3% (11) | about 1 s |
| base.en | 2.3% (12) | 0.6% (13) | 1.7% (12) | about 2 s |
| small.en | 0.0% (14) | 0.6% (13) | 0.6% (13) | about 5 s |

- **From voice to block:** Haiku, given what base.en heard, wrote the right block for all 14 lines in rhythm and all 14 in
  drone, first time.
- Some of the errors may be the reading, not the hearing: all three models heard "somewhere around between" in drone.
- Those have FEZ's words in Whisper's prompt, and many are in the lines too. Without it (`--no-prompt`), base.en had 0.6%,
  1.2% and 1.7%; what suffered was names: "Lorenz" became "Lawrence", and with tiny.en "automaton" became "Tomaton".
- **Louder** (`--louder`, a pretence: FEZ as the microphone heard it, turned up and added to the quiet set): base.en held at
  about 3% up to 18 dB louder. At 24 dB rhythm broke (12.8%, 4 lines perfect) and drone still held (2.9%).
- So echo cancelling is not needed at this level. It is one voice in one room, with no audience and no other players.
- Those times are for many lines in one go, on a busy computer. Alone, on 8 threads, base.en takes 0.7 to 1.1 s a line.
