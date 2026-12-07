"""What Whisper is told before it listens: helper.py and transcribe.py use the same, so what is scored is what plays."""

# Whisper takes a prompt: text it should think came just before, which tips it toward that text's words and spelling.
# These are FEZ's words and a player's, in no line's order.
WHISPER_PROMPT = ("FEZ synthesiser. LFO, LZX, Lorenz, envelope, cutoff, drive, wavefolder, pulser, automaton, cells, gate, release, "
                  "delay, pitch, C3, A4, semitone, octave, pentatonic, minor, random, accents, steps, route.")
