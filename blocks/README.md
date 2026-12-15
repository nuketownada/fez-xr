# FEZ by voice: the helper, and the test bench

An experiment (Josh and Ada, 6 and 7 Dec 2026): in the headset, the player says what they want to hear ("add a lead on the mod
voice"), a model writes the changes to the patch, FEZ tries them, and the player sees them and says yes before they go in. The
player says what they want to hear, never the code word by word (Josh, 6 Dec 2026). Speech is turned into text on this machine,
by whisper.cpp, never by a hosted service (Josh, 6 Dec 2026). Only the text, the patch and FEZ's manual go to the model.

It began with one block: the model was given a block and wrote it again. Then the whole patch went along, so that the player
need not explain it ("another block counts the steps in S15, so only read it"), and now the answer is changes to the whole patch
(Josh, 7 Dec 2026): the lines of the patch file that are to be different, and `remove` lines. `src/changes.h` has the form, and
why they are not simply loaded.

`nix run .#talk` is the whole thing, in the headset: src/talk.h says how it works there. This directory has the helper it
runs, and the test bench that came first, to find out how well a model does it and whether it can be heard.

    helper.py       what fez-xr runs: sound in, Whisper, the patch writer, changes out (test_helper.py tests it)
    prompt.py       FEZ's words, told to Whisper before it listens
    fez_play.c      build/fez-play: puts changes into a patch with the code the headset uses (src/changes.c), plays it on a quiet
                    synth, and reports the notes, when they came and how the registers went (or what is wrong) as JSON
    patchwriter.py  one request: FEZ's manual, the patch and the request to the model; its changes to fez-play; if FEZ refuses
                    them, FEZ's error back to the model for one more try
    cases.py        27 requests, each with a check of what is heard (not how it was done), and changes of ours that pass it; and
                    a performance, eight requests that build on each other
    eval.py         every case through a model, scored, with a report of every answer in results/
    speech.txt      the first fourteen of the requests as a person would say them, to read aloud (`fez-xr --record`, below)
    transcribe.py   what was recorded through whisper.cpp, on this machine, scored against the lines

## Running it

    nix develop .#blocks              # Python with Anthropic's SDK, FEZ, and FEZ's manual (FEZ_MANUAL)
    make blocks                       # build/fez-play
    python3 blocks/eval.py --reference                     # the checks against our own changes: no model, no cost
    python3 blocks/patchwriter.py "make the bells an octave lower" --patch some-patch.fez
    python3 blocks/eval.py                                 # the model the headset uses, every case once
    python3 blocks/eval.py --performance                   # the eight requests, one after the other
    python3 blocks/eval.py --models haiku:medium,opus:low:fast --trials 3     # a model, how hard it thinks, and how (see eval.py)

`patchwriter.py` and `eval.py` call Anthropic's API, which needs a key: `ANTHROPIC_API_KEY` in the environment, or a
profile from `ant auth login`. Every case once costs about 2 cents on Haiku, 25 on Sonnet, 50 on Opus and
a dollar on Opus in its fast mode. `eval.py` prints
an estimate for each run, worked out from the tokens the API reports.

A model on this machine instead: llama-server answers in the same form as Anthropic's API, so point the SDK at it and give
the model a name with no colons in it (one model loaded answers to any name). Its context must hold the instructions and
FEZ's manual, about 44,000 tokens, and the answer with its thinking: `-c 65536 -np 1`.

    ANTHROPIC_BASE_URL=http://localhost:8080 ANTHROPIC_API_KEY=local python3 blocks/eval.py --models gemma

## What the scores mean

Each request comes out one of three ways: right first time; right after FEZ's complaint went back to the model (a name that is
not there, a block that did not compile, or that faulted); or wrong. "Right" means FEZ played the patch with the changes in and
what was asked for is heard, by the case's check: the notes in the scale asked for, one beat in four played, the other parts as
they were. A check allows what a musician would accept (steps counted from 0 or from 1, the sequencer or code), and
`eval.py --reference` makes sure our own changes for each case pass, and that changing nothing does not. The report beside the
table has every answer, to read: a check hears what a patch does, not whether it is written as a person would want to read it.

Some requests are written as speech recognition might hear them, on purpose: "cut off", "dry of" for DRIVE, "L F O".

## Changes to the whole patch (7 Dec 2026)

Opus 5.5 at low effort in its fast mode, typed, not spoken:

| | right first time | median time | 9 in 10 under | a request |
|---|---|---|---|---|
| the 27 cases, three times each (`results/2026-12-07-1540.md`) | 81 of 81 | 1.5 s | 3.5 s | about 3.5 cents |
| the performance, five times through (`results/2026-12-07-1536.md`) | 40 of 40 | 3.5 s | 5.2 s | about 7 cents |

- **The performance** is Josh's script: kick, bass, bounce, chords, lead, trance gate, delay, riser, from a blank patch with every
  pulser off. After each request all the parts so far must still be heard.
- **The instructions were written with these very requests in view.** At the first go 10 of 24 of the performance's were right
  (some of the rest were mistakes in the checks, which took the bass for the kick): the bass went on the mod voice, so there was
  no voice left for the lead, or the chords became an arpeggio nobody asked for. What the model is told about sharing the two
  voices and about chords comes from that. So the scores say that it does these things, not how it will do with others.
- **From voice to changes**: three of Josh's recordings over the drone went through the whole helper, and all three came out
  right, one of them heard as "nipped that no effort, pulled the cutoff down instead".
- **In the headset**: Josh played the performance script by voice in the headset and said it "worked really great" (Josh, 9 Dec
  2026). That is the whole of the report so far: which lines needed a second try, and how it sounded, are not written down yet.

## A history, routes, and dropping a request (9 Dec 2026)

After playing the script in the headset, Josh found three things (Josh, 9 Dec 2026):

- **A correction could not be understood.** He asked for the lead's notes to be picked by the automaton's density; the answer
  made the notes from the density instead of choosing among the ones the lead had, and after a yes those were gone from the
  patch, so "no, from the notes it had" had nothing to go on. Now fez-xr keeps what became of the last six requests and sends it
  with each one (src/talk.h): the words, the sentence, yes or no, the changes a no turned away and the lines that would take a
  yes back. Tried with that case made up again: the lead of `TWO_PARTS` (cases.py), a yes to changes that put `CADENS @ 8 / C4 + MDPITCH !`
  in place of its notes, then "no, I meant pick from the notes it was already playing". Opus low fast without the
  history took the bass line's notes twice out of two; with it, it went back to the lead's own colour 10 over G4 both times, with
  the density choosing among them.
- **It wrote code where a route would do.** The instructions now say to use a route when a setting should follow something
  that moves, and to keep what a part has when it is to be driven by a new source. Neither line has been shown to make a
  difference: five such requests on the Eighths patch, three times each, came out the same with the old instructions and the new
  (routes for the filter wobble, the envelope on the fold, the LFO on the lead's pitch and the automaton on the echo; code for
  the attractor on the bass's fold, which has to be code since the kick shares that voice), and the density request on
  `TWO_PARTS` kept the lead's notes three times out of three with the old instructions too. The request Josh saw go to code is
  not known, so it has not been tried again.
- **A request asked by mistake could not be dropped.** A tap while it is worked on did drop it, but nothing said so; now the
  strip says it, a tap says "DROPPED", and the helper is told, so it does not ask the model if it has not yet, or try again.
  (A request the model is already working on runs to its end at the API: there is no stopping it from here.)

The new instructions made the model gate the lead through a smoothed value routed to MDLVL, which the tresillo check could
not hear: fez-play reported what blocks write, not what routes add. It now also reports the registers routes go to as the
voice has them, at every tick one changes ("heard"), and the gate check listens to that. With that mended, today's runs
(`results/2026-12-09-1500.md` to `-1505.md`, scored again: each says so at its top): the cases 26 and 27 of 27, and the
performance 32 of 32 in four runs. The one wrong case ("finer") had a kick that used SKIP the wrong way round, so it played
on the wrong sixteenths: the model's mistake, and not about routes.

## Other models: open ones, on Signi and through OpenRouter (14 Dec 2026)

Two questions: could the patch be changed with nothing leaving the machine, and which open model could teach a small one
(fine-tuning it on the big one's answers, so that it needs no manual in its prompt; open, since Anthropic's terms do not allow
training other models on Claude's). Every request carries the instructions and FEZ's manual, about 44,000 tokens. The
reports are `results/2026-12-14-NNNN.md`, named below by their last part.

| | right first time | right after retry | wrong | median time | 9 in 10 under | cost |
|---|---|---|---|---|---|---|
| **For comparison** | | | | | | |
| Opus 5.5, low, fast (`results/2026-12-07-1540.md`) | 81 of 81 | | | 1.5 s | 3.5 s | about 3.5 cents a request |
| **Through OpenRouter, 3 trials each (81)** | | | | | | |
| Kimi K3, high effort, Moonshot AI only (`-2123`) | 79 | 0 | 2 | 8.5 s | 30.0 s | $1.82 |
| Kimi K3.1 Pro, high effort, BaseTen's fp8 only (`-2322`) | 78 | 0 | 3 | 5.5 s | 23.5 s | $1.54 |
| Kimi K3.1 Pro, low effort, BaseTen's fp8 only (`-2338`) | 77 | 0 | 4 | 3.4 s | 12.0 s | $1.23 |
| Kimi K3, OpenRouter's own reasoning at high, Moonshot AI only (`-2217`, 80: the 81st crashed a check) | 76 | 1 | 3 | 15.8 s | 120 s | about $3 |
| Kimi K3, low effort, Moonshot AI only (`-2204`) | 74 | 1 | 6 | 6.0 s | 19.5 s | $1.51 |
| Kimi K3, low effort, any provider (`-1901`, `-1908`) | 72 | 3 | 6 | 2.3 s | 6.1 s | $1.28 |
| DeepSeek V4.1 Flash 1017, BaseTen's fast tier only (`-1959`) | 70 | 1 | 10 | 4.2 s | 15.4 s | $0.30 |
| GLM-5.4 (`-1947`) | 65 | 0 | 16 | 1.8 s | 6.9 s | $1.49 |
| DeepSeek V4 Pro (`-1915`) | 64 | 3 | 14 | 10.9 s | 44.8 s | $1.75 |
| **Through OpenRouter, 1 trial (27)** | | | | | | |
| Qwen4-35B-A3B (`-1953`) | 19 | 0 | 8 | 2.4 s | 20.9 s | $0.06 |
| **On Signi's RTX 4000 Ada (12 GB), in llama-server, 1 trial (27)** | | | | | | |
| Qwen3.6-35B-A3B, thinking (`-1758`) | 17 | 1 | 9 | 55.5 s | 193 s | |
| Qwen3.6-35B-A3B, no thinking (`-1839`) | 14 | 0 | 13 | 3.3 s | 10.5 s | |
| Qwen3.5-9B, thinking (`-1907`) | 12 | 0 | 15 | 73.1 s | 273 s | |
| Qwen3.5-9B, no thinking (`-1854`) | 8 | 0 | 19 | 3.7 s | 9.4 s | |
| Qwen3.5-4B, no thinking (`-2050`) | 5 | 0 | 22 | 1.8 s | 333 s | |
| Qwen3.5-4B, thinking, stopped after 6 (`-2116`) | 2 | 1 | 3 | | | |
| Gemma 4 12B, thinking, stopped after 17 (`-gemma`) | 7 | 2 | 8 | 240 s | | |
| **Without the manual** (`eval.py --no-manual`, as a fine-tuned model is asked), on Signi | | | | | | |
| Qwen3.6-35B-A3B, no thinking, untrained (15 Dec 2026, `2026-12-15-0320.md`) | 3 | 2 | 22 | 5.7 s | 59.8 s | |

**Teachers.** Kimi K3 comes closest to Opus, and how hard it thinks matters more than who serves it. Through OpenRouter its
effort can be asked two ways, which it takes very differently: the API's `output_config` effort (`kimi-k3:high`) or
OpenRouter's own `reasoning` setting (`kimi-k3:high:reasoning`, sent alone, since with both the API's wins). On a test question
it thought for 36 tokens at the API's low, about 1,000 at its high and 5,400 at OpenRouter's high. On the cases, low effort was
75 of 81 both on Moonshot AI's own servers and on whatever OpenRouter chose (mostly 4-bit builds), so the build cost nothing;
high effort made it 79, for a fifth more money (about 515 tokens an answer against 230); OpenRouter's deeper setting was no
better, at twice the time (kick it got wrong twice, after two minutes or more of thinking each). Moonshot's own servers were
slower than the 4-bit ones at the same effort (6.0 s against 2.3 s). Kimi K3.1 Pro at high effort, on BaseTen's fp8 build
(BaseTen serves it about ten times quicker to the first token than Moonshot's own 4-bit one, at the same price), was as good
within a case (kick wrong twice, the pitch rising for the envelope's sign; arpeggio once, close), quicker, and a third
cheaper per answer: $2, $0.20 and $10 a million against K3's $3, $0.30 and $15, though it writes more (about 750 tokens an
answer to K3's 515). Unlike K3 it hardly needs the effort: at low it was 77 of 81 (K3: 75), at high 78 (K3: 79), so at low
it is the quickest and cheapest of the good ones, about 1.5 cents an answer (one miss more: own-notes, with F sharp for G). Most of the open models' mistakes are code that FEZ takes and that does the
wrong thing (a climb starting a semitone high, a kick whose pitch rises because the envelope's route is turned the wrong way,
notes past the range asked for), which fez-play cannot catch: a dataset made from Kimi's answers would carry about one in
twenty such, unless each request is answered twice and kept only when both agree, or the teacher checks what FEZ played. All
of these models are open and their licences allow training on their answers: DeepSeek and GLM MIT, Qwen Apache 2.0, Kimi K3
its own, which asks more only of services with over $20 million a year in revenue or 100 million users.

**OpenRouter sends each request to one of many providers** (Kimi K3 had 29, most serving it at 4 bits, at prices 30 times
apart), each with its own cache. A request that lands on a provider without the manual in its cache pays for all of it again:
GLM-5.4's 9 such requests of 84 took 6.8 s and cost 5.8 cents, where the 75 cached ones took 1.4 s and 1.2 cents. Each report
now says who served every request and what the cache did, and `--provider` keeps to one (DeepSeek Flash on `baseten/fast`:
all 83 cached, at a third of a cent each). BaseTen's fast tier writes about 600 tokens a second, its usual one 190; pinned to
one provider, a request it is too busy for waits and tries again (the first try at this run stopped on one). That run's times
include BaseTen's waits: 31 of its 83 requests took more than 3 s longer than their length explains, about 256 s in all
(worked out from what each cost, at BaseTen's prices and 600 tokens a second), and without them its median would be about
1.0 s. Since then the times leave out the waits for a busy service, and each report says how many tries failed and how long
was spent waiting (patchwriter.ask_model).

**On Signi.** Qwen3.5-4B (Q6_K, 5 GB with 64k of context) writes about 70 tokens a second, the quickest here, but without
fine-tuning gets 5 of 27, some answers running on for thousands of tokens; with thinking it took minutes a request and was
stopped. Qwen3.6-35B-A3B (unsloth's UD-Q4_K_M, 21 GB) does not fit on the card: 26 of its 40 layers' experts stay in
the computer's memory, and each token goes between the two, about 39 tokens a second. Qwen3.5-9B (Q6_K) fits whole, with room
for Whisper's small.en, but writes at about 42 and is wrong more often. Thinking is most of the time; without it
(`--models NAME::quick`, which asks llama-server's chat template not to think) a request takes seconds, and half or more are
wrong. Their mistakes too are about FEZ, not music: a register added to on every note until it sticks, a root forgotten,
labels, a word left short of a number. The server for the 35B: `-ngl 99 --n-cpu-moe 26 -fa on --jinja -c 65536 -np 1
--cache-type-k q8_0 --cache-type-v q8_0 -b 2048 -ub 2048 --no-mmproj --load-mode none --no-reasoning-preserve`; for the 9B the
same without `--n-cpu-moe`, `-b`, `-ub` and `--load-mode`.

**The "before" for fine-tuning.** Asked without the manual, as a model fine-tuned on FEZ will be (fez-distill), the
untrained Qwen3.6-35B-A3B got 5 of 27: it invents words FEZ does not have (IF, RAND, ADD, PULSE), writes patch lines in forms
FEZ does not read, and routes from things that are not sources. What a fine-tuned one scores the same way is the measure.

**Scored by the wrong FEZ at first.** build/fez-play was not rebuilt when FEZ became 0.10.2 (the Makefile now rebuilds it), so
the first local runs were scored by 0.8.0. The Qwen3.6 reports were scored again (`eval.py --rescore`, noted at the top of
each), and only the first, stopped run changed (`-1741`, now 5 of 5). Gemma's could not be (its answers were lost when it was
stopped); its mistakes, labels and the stack, are the same in either.

## One block, given the whole patch, and which model is quickest (7 Dec 2026)

(Before the answer was changes to the whole patch: the model wrote one block again. `git show 2c355e9` has that code.)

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
- **On Signi's card** (`#talk-cuda`, 14 Dec 2026, Ada): one 6.3 s line, said by espeak, not a person, with nothing else on
  the card. The middle of five runs, start to finish, first starting `whisper-cli` for each line as the helper used to,
  then sending it to `whisper-server`, which has the model loaded already, as the helper does now:

  | | whisper-cli, CPU (8 threads) | whisper-cli, CUDA | whisper-server, CPU | whisper-server, CUDA |
  |---|---|---|---|---|
  | base.en | 1.47 s | 0.54 s | 1.13 s | 0.05 s |
  | small.en | 3.77 s | 0.67 s | 3.60 s | 0.08 s |

  Nearly all of whisper-cli's time on the card was starting: a new process, CUDA, the model sent to the card. The server
  does that once, in 0.3 to 0.4 s as the helper starts, and keeps the model in the card's memory while it runs. So on the
  card even small.en, the one that heard best above, hears a line in under a tenth of a second. Both heard the same either
  way: base.en "the mace darker" and "a fall on the floor kick", small.en "the base darker" and "a 4 on the floor kick".
  Not yet tried on a person's voice, nor in the headset.
