# "The British Grenadiers" for two fifes and field drums, 2/4 march, loopable.
# Melody: J. S. Kerr, Merry Melodies vol. 3 (c. 1880), public domain.
# Samples: Versilian VSCO-2-CE piccolo, VCSL rope-tension snare and bass drum, all CC0.
import sys, os, glob, random
import numpy as np
from scipy.io import wavfile
from scipy.signal import resample_poly, fftconvolve
SR = 44100
SAMP, OUT = sys.argv[1], sys.argv[2]
random.seed(7); rng = np.random.default_rng(7)

def load(path):
    sr, x = wavfile.read(path)
    x = x.astype(np.float32)
    if x.ndim > 1: x = x.mean(axis=1)
    peak = np.abs(x).max() or 1
    x /= peak
    if sr != SR: x = resample_poly(x, SR, sr).astype(np.float32)
    return x

def f0(x):  # rough pitch of a sustained sample (autocorrelation on the middle 0.5 s)
    m = len(x) // 2; seg = x[m:m + 8192] * np.hanning(8192)
    ac = np.correlate(seg, seg, 'full')[8191:]
    lo, hi = int(SR / 2500), int(SR / 300)
    lag = lo + np.argmax(ac[lo:hi])
    return 69 + 12 * np.log2(SR / lag / 440)

def p_name(s):
    n = {'C':0,'D':2,'E':4,'F':5,'G':7,'A':9,'B':11}[s[0]]; i = 1
    if s[i] == '#': n += 1; i += 1
    return 12 * (int(s[i:]) + 1) + n
PIC = []
for p in sorted(glob.glob(os.path.join(SAMP, '**/Piccolo/Sus/*.wav'), recursive=True)):
    x = load(p); nm = os.path.basename(p).split('_')[1]          # written pitch; a piccolo sounds an octave higher
    PIC.append((p_name(nm) + 12, x))
    print('piccolo', nm, '-> midi', PIC[-1][0], 'autocorr %.2f' % f0(x))
SN = {}
for p in glob.glob(os.path.join(SAMP, '**/*Rope Tension*/**/*.wav'), recursive=True):
    b = os.path.basename(p); layer = int(b.split('_vl')[1][0]); side = 'hi' if '/Hi/' in p else 'lo'
    SN.setdefault((side, layer), []).append(load(p))
BD = {}
for p in glob.glob(os.path.join(SAMP, '**/Bass Drum 1/*.wav'), recursive=True):
    v = int(os.path.basename(p).split('_v')[1][0]); BD.setdefault(v, []).append(load(p))
SN_LAYERS = sorted({l for _, l in SN}); BD_LAYERS = sorted(BD)
print('snare layers', sorted(SN), 'bass', BD_LAYERS)

BPM = 112                      # quarter notes per minute, 2/4
Q = 60 / BPM; E = Q / 2         # one Kerr beat = one eighth here
N = {'C':0,'D':2,'E':4,'F':5,'G':7,'A':9,'B':11}
def p(s):
    n = N[s[0]]; i = 1
    if s[i] == '#': n += 1; i += 1
    return 12 * (int(s[i:]) + 1) + n
A = [(0,'D4',1),(1,'G4',1),(2,'D4',1),(3,'G4',1),(4,'A4',1),(5,'B4',2),(7,'A4',1),(8,'B4',.5),(8.5,'C5',.5),
     (9,'D5',1),(10,'G4',1),(11,'B4',.5),(11.5,'A4',.5),(12,'G4',.5),(12.5,'F#4',.5),(13,'G4',3)]
TUNE = A + [(b+16,n,d) for b,n,d in A] + [
     (32,'E5',.5),(32.5,'E5',.5),(33,'D5',1.5),(34.5,'E5',.5),(35,'D5',1),(36,'C5',1),(37,'B4',1.5),(38.5,'C5',.5),
     (39,'D5',1),(40,'D5',1),(41,'E5',1),(42,'E5',1),(43,'D5',.5),(43.5,'C5',.5),(44,'B4',.5),(44.5,'A4',.5),
     (45,'G4',2),(47,'F#4',1),(48,'D4',.5),(48.5,'D4',.5)] + [(b+48,n,d) for b,n,d in A[1:]]
SHIFT = 7 + 12                 # G -> D major, fife register (sounds an octave above written)
SCALE_D = [2,4,6,7,9,11,1]
def third_below(m):
    pc = m % 12
    if pc not in SCALE_D: return m - 3
    i = SCALE_D.index(pc); return m - ((pc - SCALE_D[(i - 2) % 7]) % 12)

def mix(buf, x, t, gain, pan=0.0):
    i = int(round(t * SR))
    if i < 0: x = x[-i:]; i = 0
    n = min(len(x), len(buf) - i)
    if n <= 0: return
    l = gain * np.sqrt(0.5 * (1 - pan)); r = gain * np.sqrt(0.5 * (1 + pan))
    buf[i:i+n, 0] += x[:n] * l; buf[i:i+n, 1] += x[:n] * r

def fife(midi, dur, vel):
    f, x = min(PIC, key=lambda s: abs(s[0] - midi))
    ratio = 2 ** ((midi - f) / 12)
    start = int(0.03 * SR)                             # skip the sample's soft onset a little: crisp tongued attack
    need = int((dur + 0.08) * SR * ratio) + 64
    seg = x[start:start + need]
    if len(seg) < need: seg = np.pad(seg, (0, need - len(seg)))
    idx = np.arange(0, len(seg) - 1, ratio)            # linear-interp resample = pitch shift
    y = np.interp(idx, np.arange(len(seg)), seg).astype(np.float32)
    n_on = int(dur * 0.9 * SR)                         # small articulation gap like a tongued fife
    env = np.ones(len(y), np.float32)
    a = int(0.012 * SR); env[:a] = np.linspace(0, 1, a)
    rel = int(0.05 * SR); env[n_on:n_on+rel] = np.linspace(1, 0, min(rel, len(env) - n_on))[:max(0, len(env[n_on:n_on+rel]))]
    env[n_on+rel:] = 0
    return y * env * vel

def snare(vel, side='hi'):
    lay = SN_LAYERS[min(len(SN_LAYERS) - 1, int(vel * len(SN_LAYERS)))]
    opts = SN.get((side, lay)) or SN[next(k for k in SN if k[1] == lay)]
    return random.choice(opts) * (0.35 + 0.65 * vel)
def bass(vel):
    lay = BD_LAYERS[min(len(BD_LAYERS) - 1, int(vel * len(BD_LAYERS)))]
    return random.choice(BD[lay]) * (0.4 + 0.6 * vel)

# drum vocabulary (times in quarters from bar start, a 2/4 bar = 2 quarters)
def hit(buf, t, v, side='hi'):   mix(buf, snare(v, side), t + rng.normal(0, 0.003), 0.55, -0.1)
def flam(buf, t, v):            hit(buf, t - 0.028, v * 0.45); hit(buf, t, v)
def drag(buf, t, v):            hit(buf, t - 0.07, v * 0.4); hit(buf, t - 0.04, v * 0.4); hit(buf, t, v)
def roll(buf, t0, t1, v0, v1):  # open double-stroke roll ending just before t1
    s = 0.045; t = t0; n = int((t1 - t0) / s)
    for i in range(n): hit(buf, t0 + i * s, v0 + (v1 - v0) * i / max(1, n))
def bd(buf, t, v):              mix(buf, bass(v), t, 0.9, 0.05)

def drum_bar(buf, t, kind):
    if kind == 'A':     # flam, tap, five-stroke roll to the accent on 2, tap
        flam(buf, t, .95); hit(buf, t + E, .55); roll(buf, t + 1.5*E, t + 2*E*Q/Q, .45, .6)
        flam(buf, t + 2*E, .9); hit(buf, t + 3*E, .55)
    elif kind == 'B':   # flam-tap pattern with drags
        flam(buf, t, .95); hit(buf, t + E/2, .5); hit(buf, t + E, .6); drag(buf, t + 1.5*E, .6)
        flam(buf, t + 2*E, .9); hit(buf, t + 2.5*E, .5); drag(buf, t + 3*E, .7); hit(buf, t + 3.5*E, .5)
    elif kind == 'C':   # cadence: seven-stroke roll into a flam, held
        flam(buf, t, 1.0); roll(buf, t + E, t + 2*E, .5, .75); flam(buf, t + 2*E, 1.0)
    elif kind == 'R':   # long roll building through the bar
        roll(buf, t, t + 4*E - 0.02, .35, .85)
    elif kind == 'S':   # steady eighths, used under the pickup bars
        for i in range(4): (flam if i % 2 == 0 else hit)(buf, t + i*E, .8 if i % 2 == 0 else .5)
    bd(buf, t, .95); bd(buf, t + 2*E, .7)

BAR = 4 * E                     # a 2/4 bar = 4 Kerr beats
INTRO_BARS = 4                  # drum roll-off
TUNE_BARS = 16                  # 64 Kerr beats
LINK_BARS = 2
TOTAL_BARS = INTRO_BARS + 2 * TUNE_BARS + LINK_BARS
LOOP = TOTAL_BARS * BAR
buf = np.zeros((int((LOOP + 3) * SR), 2), np.float32)

# drum roll-off: three flams, a long roll, a cadence; fifes enter on the pickup at the end of bar 4
t = 0
for i, k in enumerate(['S', 'R', 'S', 'C']): drum_bar(buf, i * BAR, k)
FLUTE = []   # (time s, midi, dur s, vel, voice) rendered with FluidSynth's flute: tuned, mellow, no phasing
def tune(start, harmony):
    for b, n, d in TUNE:
        m = p(n) + SHIFT - 12; at = start + b * E; dur = d * E * 0.92
        FLUTE.append((at, m, dur, 100, 0))
        if harmony and not ((b % 16) in (0, 13, 15) or b >= 63):
            FLUTE.append((at, third_below(m), dur, 72, 1))
    # drums: bars start on Kerr beat 1, 5, 9, ...
    pattern = ['A','B','A','C'] * 2 + ['B','A','B','C'] + ['A','B','A','C']
    for bar in range(16): drum_bar(buf, start + (1 + 4*bar) * E, pattern[bar])
first = INTRO_BARS * BAR - E    # pickup on the last eighth of the roll-off
tune(first, False)
second = first + TUNE_BARS * BAR
tune(second, True)
link = second + 1 * E + TUNE_BARS * BAR   # after the final bar: two bars of drums back into the roll-off
for i, k in enumerate(['B', 'R']): drum_bar(buf, link + i * BAR, k)

import mido, subprocess
mf = mido.MidiFile(ticks_per_beat=960); tr0 = mido.MidiTrack(); mf.tracks.append(tr0)
tr0.append(mido.MetaMessage('set_tempo', tempo=1000000, time=0))   # 1 beat = 1 s, so ticks = seconds*960
for ch in (0, 1):
    tr = mido.MidiTrack(); mf.tracks.append(tr)
    tr.append(mido.Message('program_change', channel=ch, program=73, time=0))
    tr.append(mido.Message('control_change', channel=ch, control=10, value=48 if ch == 0 else 80, time=0))
    tr.append(mido.Message('control_change', channel=ch, control=91, value=0, time=0))
    evs = []
    for at, m, dur, v, voice in FLUTE:
        if voice != ch: continue
        evs.append((int(at*960), 1, mido.Message('note_on', channel=ch, note=m, velocity=v)))
        evs.append((int((at+dur)*960), 0, mido.Message('note_off', channel=ch, note=m, velocity=0)))
    last = 0
    for t_, _, msg in sorted(evs, key=lambda e: (e[0], e[1])):
        tr.append(msg.copy(time=t_ - last)); last = t_
mf.save(OUT + '_fl.mid')
subprocess.run(['fluidsynth', '-ni', '-g', '0.7', '-r', str(SR), '-R', '0', '-C', '0', '-F', OUT + '_fl.wav',
                '/usr/share/soundfonts/FluidR3_GM.sf2', OUT + '_fl.mid'], check=True, capture_output=True)
sr_, fl = wavfile.read(OUT + '_fl.wav'); fl = fl.astype(np.float32) / 32768
n = min(len(fl), len(buf)); buf[:n] += fl[:n] * 0.9
# room: short synthetic reverb (parade ground, not a hall)
ir_len = int(1.1 * SR); tt = np.arange(ir_len) / SR
ir = (rng.standard_normal(ir_len) * np.exp(-tt * 5.5)).astype(np.float32); ir[:int(0.012*SR)] = 0; ir /= np.abs(ir).sum() ** 0.5 * 6
wet = np.stack([fftconvolve(buf[:, c], ir)[:len(buf)] for c in range(2)], axis=1)
out = buf + 0.35 * wet
L = int(round(LOOP * SR))
body = out[:L].copy(); tail = out[L:]
body[:len(tail)] += tail[:L]                # fold the tail into the start: seamless loop
body /= np.abs(body).max() / 0.7
wavfile.write(OUT + '.wav', SR, (body * 32767).astype(np.int16))
print('loop seconds %.3f' % (L / SR))
