# Last Stand victory fanfare (~6 s) and round-won jingle (~2 s): original compositions, rendered
# with FluidSynth + FluidR3_GM (code-to-music skill workflow; MIDI built with music21, programs and
# velocities set with mido). Output: sounds/victory.wav, sounds/round_won.wav (22050 Hz mono).
# python fanfare.py <soundfont.sf2> <outdir>
import random, subprocess, sys, os, tempfile
from music21 import stream, note, chord, tempo
from mido import MidiFile, Message
from pydub import AudioSegment

SF, OUT = sys.argv[1], sys.argv[2]
random.seed(5)

def hum(n, vel, jitter=4):
    n.volume.velocity = max(1, min(127, vel + random.randint(-jitter, jitter)))
    return n

def build_victory():
    parts = {k: stream.Part() for k in ("tpt", "horn", "trb", "str", "timp", "perc")}
    parts["tpt"].insert(0, tempo.MetronomeMark(number=104))
    q = 1.0
    # pickup: three quick trumpet notes (triplet eighths) on F, then the rising call Bb - D - F - Bb
    for i, p in enumerate(["F4", "F4", "F4"]):
        parts["tpt"].insert(i / 3.0, hum(note.Note(p, quarterLength=1 / 3.0), 92))
    call = [("B-4", 1.0, 1.0), ("D5", 2.0, 0.5), ("F5", 2.5, 0.5), ("B-5", 3.0, 1.0), ("A5", 4.0, 0.5), ("B-5", 4.5, 3.5)]
    for p, off, d in call:
        parts["tpt"].insert(off, hum(note.Note(p, quarterLength=d), 100))
    # horns and trombones: harmony under the call (Bb - Eb/G - F - Bb)
    harm = [(1.0, ["D4", "F4"], 1.0), (2.0, ["E-4", "G4"], 1.0), (3.0, ["D4", "F4"], 1.0), (4.0, ["C4", "F4"], 0.5), (4.5, ["D4", "F4", "B-4"], 3.5)]
    for off, ps, d in harm:
        parts["horn"].insert(off, hum(chord.Chord(ps, quarterLength=d), 84))
    low = [(1.0, ["B-2", "F3"], 1.0), (2.0, ["E-3", "B-3"], 1.0), (3.0, ["D3", "F3"], 1.0), (4.0, ["F2", "C3"], 0.5), (4.5, ["B-1", "B-2", "F3"], 3.5)]
    for off, ps, d in low:
        parts["trb"].insert(off, hum(chord.Chord(ps, quarterLength=d), 86))
    # strings: sustained bed from the call, big chord at the end
    parts["str"].insert(1.0, hum(chord.Chord(["B-3", "D4", "F4", "B-4"], quarterLength=3.0), 62))
    parts["str"].insert(4.0, hum(chord.Chord(["A3", "C4", "F4", "C5"], quarterLength=0.5), 66))
    parts["str"].insert(4.5, hum(chord.Chord(["B-2", "F3", "B-3", "D4", "F4", "B-4", "D5"], quarterLength=3.5), 72))
    # timpani: hits on the beats, a roll into the last chord that fades
    for off in (1.0, 2.0, 3.0):
        parts["timp"].insert(off, hum(note.Note("B-2" if off != 2.0 else "F2", quarterLength=0.5), 96))
    t = 4.0
    v = 70
    while t < 4.5:
        parts["timp"].insert(t, hum(note.Note("F2", quarterLength=0.0625), v, 2)); t += 0.0625; v += 4
    parts["timp"].insert(4.5, hum(note.Note("B-2", quarterLength=0.5), 110))
    t, v = 5.0, 80
    while t < 7.0:
        parts["timp"].insert(t, hum(note.Note("B-2", quarterLength=0.0625), int(v), 2)); t += 0.0625; v -= 1.6
    # cymbal crash on the last chord (drum channel)
    parts["perc"].insert(4.5, hum(note.Note(49, quarterLength=2.0), 92, 0))
    parts["perc"].insert(1.0, hum(note.Note(57, quarterLength=1.0), 60, 0))
    order = ["tpt", "horn", "trb", "str", "timp", "perc"]
    progs = {"tpt": 56, "horn": 60, "trb": 57, "str": 48, "timp": 47, "perc": None}
    return parts, order, progs

def build_round_won():
    parts = {k: stream.Part() for k in ("tpt", "brass", "str", "timp")}
    parts["tpt"].insert(0, tempo.MetronomeMark(number=132))
    for off, p, d in [(0.0, "C5", 0.5), (0.5, "C5", 0.25), (0.75, "F5", 0.25), (1.0, "A5", 2.0)]:
        parts["tpt"].insert(off, hum(note.Note(p, quarterLength=d), 98))
    parts["brass"].insert(1.0, hum(chord.Chord(["F3", "C4", "F4", "A4"], quarterLength=2.0), 84))
    parts["str"].insert(1.0, hum(chord.Chord(["F3", "A3", "C4", "F4", "C5"], quarterLength=2.0), 64))
    parts["timp"].insert(0.0, hum(note.Note("C3", quarterLength=0.5), 86))
    parts["timp"].insert(1.0, hum(note.Note("F2", quarterLength=1.0), 104))
    return parts, ["tpt", "brass", "str", "timp"], {"tpt": 56, "brass": 61, "str": 48, "timp": 47}

def render(build, name, tail_ms):
    parts, order, progs = build()
    score = stream.Score()
    for k in order: score.append(parts[k])
    tmp = tempfile.mkdtemp()
    mpath, wpath = os.path.join(tmp, name + ".mid"), os.path.join(tmp, name + ".wav")
    score.write("midi", fp=mpath)
    mid = MidiFile(mpath)
    tracks = [t for t in mid.tracks if any(m.type == "note_on" and m.velocity > 0 for m in t)]
    assert len(tracks) == len(order), (len(tracks), order)
    for k, tr in zip(order, tracks):
        if progs[k] is None:
            for m in tr:
                if hasattr(m, "channel"): m.channel = 9
            continue
        pos = next((j for j, m in enumerate(tr) if not m.is_meta), len(tr))
        ch = next((m.channel for m in tr if hasattr(m, "channel")), 0)
        tr.insert(pos, Message("program_change", program=progs[k], channel=ch, time=0))
    mid.save(mpath)
    subprocess.run(["fluidsynth", "-ni", "-g", "0.9", "-r", "44100", "-F", wpath, SF, mpath], check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    a = AudioSegment.from_wav(wpath)
    # trim leading silence, keep the natural release, then fade the last part out
    start = 0
    while start < len(a) and a[start:start + 10].dBFS < -50: start += 10
    a = a[start:]
    end = len(a)
    while end > 0 and a[end - 10:end].dBFS < -55: end -= 10
    a = a[:end].fade_out(tail_ms)
    a = a.set_channels(1).set_frame_rate(22050).normalize(headroom=1.5)
    a.export(os.path.join(OUT, name + ".wav"), format="wav")
    print(name, round(len(a) / 1000, 2), "s")

render(build_victory, "victory", 1400)
# render(build_round_won, "round_won_orch", 500)   # orchestral round jingle: the synth one (round_won.py) was chosen
