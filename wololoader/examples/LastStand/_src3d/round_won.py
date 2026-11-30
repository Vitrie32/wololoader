# Last Stand "round won" jingles, made here (no game audio): a bright rising fanfare with a
# chime on top, in the spirit of the game's "upgrade done". python3 round_won.py <outdir>
import math, random, struct, wave, sys
R = 22050
def note(f, t0, dur, amp, kind):
    out = []
    for i in range(int(dur * R)):
        t = i / R
        att = min(1.0, t / 0.012)
        env = att * math.exp(-t * (2.6 if kind == 'brass' else 5.5))
        if kind == 'brass':   # odd/even harmonics with a slight vibrato: a small horn
            vib = 1 + 0.004 * math.sin(2 * math.pi * 5.5 * t)
            v = sum(math.sin(2 * math.pi * f * k * vib * t) / k ** 1.25 for k in range(1, 8))
        else:                 # bell: inharmonic partials
            v = (math.sin(2*math.pi*f*t) + 0.6*math.sin(2*math.pi*f*2.76*t) + 0.35*math.sin(2*math.pi*f*5.4*t))
        out.append((t0 + t, v * env * amp))
    return out
def render(path, parts, dur):
    buf = [0.0] * int(dur * R)
    for p in parts:
        for t, v in p:
            i = int(t * R)
            if 0 <= i < len(buf): buf[i] += v
    # small room: two echoes
    for d, g in ((0.09, 0.25), (0.17, 0.12)):
        k = int(d * R)
        for i in range(len(buf) - 1, k - 1, -1): buf[i] += buf[i - k] * g
    peak = max(abs(x) for x in buf) or 1
    with wave.open(path, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(R)
        w.writeframes(b''.join(struct.pack('<h', int(x / peak * 0.85 * 32767)) for x in buf))
out = sys.argv[1]
C4, E4, G4, C5, E5, G5 = 261.6, 329.6, 392.0, 523.3, 659.3, 784.0
# A: three quick horn notes up, then the chord with a chime
render(out + '/round_won.wav', [note(G4, 0.00, 0.25, 0.5, 'brass'), note(C5, 0.13, 0.25, 0.5, 'brass'),
       note(E5, 0.26, 1.2, 0.5, 'brass'), note(C5, 0.26, 1.2, 0.35, 'brass'), note(G4, 0.26, 1.2, 0.3, 'brass'),
       note(1568.0, 0.30, 1.0, 0.25, 'bell'), note(2093.0, 0.42, 0.9, 0.18, 'bell')], 1.9)
# (variant B, a longer call, was not chosen)
