# Writing blocks by voice: the test bench

An experiment (Josh and Ada, 6 Dec 2026): in the headset, the player says what they want a block to do ("play a random
note from C minor every fourth time"), a small, cheap model writes the block, FEZ checks it, and the player sees it and
says yes before it plays. The player says what they want to hear, never the code word by word (Josh, 6 Dec 2026).
Speech will be turned into text on this machine, by a local model such as whisper.cpp, never by a hosted service
(Josh, 6 Dec 2026). Only the text, the block and FEZ's manual go to the model that writes the block.

The part that decides whether the idea works is whether the model writes good blocks, so that comes first, here, with
typed requests: no headset, no microphone. Nothing here is part of fez-xr yet.

    fez_block.c     build/fez-block: compiles a block with FEZ's own compiler, runs it 64 times on a quiet synth, and
                    reports what it wrote, run by run (or FEZ's error) as one line of JSON
    blockwriter.py  one request: FEZ's manual, the block now and the request to the model; its block to fez-block; if
                    FEZ refuses it, FEZ's error back to the model for one more try
    cases.py        fourteen requests, each with a check of what the block does when it runs (not how it is written),
                    and a reference block of ours that passes it
    eval.py         every case through a model, scored, with a report of every block in results/
    speech.txt      the same fourteen requests as a person would say them, to read aloud
    record.sh       records them, with what FEZ is playing alongside

## Running it

    nix develop .#blocks              # Python with Anthropic's SDK, FEZ, and FEZ's manual (FEZ_MANUAL)
    make blocks                       # build/fez-block
    python3 blocks/eval.py --reference                     # the checks against our own blocks: no model, no cost
    python3 blocks/blockwriter.py "make the bells an octave lower" --block some-block.fez
    python3 blocks/eval.py                                 # Haiku and Sonnet, every case once

`blockwriter.py` and `eval.py` call Anthropic's API, which needs a key: `ANTHROPIC_API_KEY` in the environment, or a
profile from `ant auth login`. A run of every case on Haiku costs well under a cent once the manual is cached; Sonnet
about twenty times that. `eval.py` prints the cost of each run, worked out from the tokens the API reports.

## What the scores mean

Each case comes out one of three ways: right first time; right after FEZ's complaint went back to the model (it did
not compile, or it faulted); or wrong. "Right" means FEZ ran the block and it did what was asked, by the case's check:
the notes in the scale asked for, one run in four played, a route of about the weight asked for. A check allows what a
musician would accept (steps counted from 0 or from 1, FEZ's quantiser or arithmetic for a scale), and
`eval.py --reference` makes sure our own block for each case passes, so a wrong check is found before it marks a
model down. The report beside the table has every block the model wrote, to read: a check sees what a block does, not
whether it is written as a person would want to read it.

Some requests are written as speech recognition might hear them, on purpose: "cut off", "dry of" for DRIVE, "L F O".

## Recording speech

In a performance FEZ plays loudly into the room (Josh, 6 Dec 2026), so speech recognition has to work through it:
turning FEZ down while the player talks would be heard. To find out how well it does, on the machine with the headset:

    nix run github:nuketownada/fez-xr#record -- quiet        # then loud, drone ...: a name for each set
    nix run github:nuketownada/fez-xr#record -- loud NODE    # a microphone other than the default input

It shows each line of `speech.txt` and records the microphone and the machine's own output into `fez-speech/`. The
recordings are someone's voice and this repository is public, so they are never committed (`.gitignore` has them).
