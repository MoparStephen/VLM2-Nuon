"""Generate a 30 s stereo 44.1 kHz 16-bit test track (128 BPM) for vlm2run.
usage: python -I make_test_wav.py out.wav [seconds]
"""
import sys, math, struct, random
out = sys.argv[1]; secs = float(sys.argv[2]) if len(sys.argv) > 2 else 30
SR = 44100; N = int(SR * secs); bpm = 128; beat = 60 / bpm
random.seed(1)
def midi(n): return 440 * 2 ** ((n - 69) / 12)
bass = [36, 36, 43, 41]; arp = [60, 64, 67, 72, 67, 64]; chords = [[48, 52, 55], [48, 52, 55], [55, 59, 62], [53, 57, 60]]
L = [0.0] * N; R = [0.0] * N
for i in range(N):
    t = i / SR; b = t / beat; bar = int(b // 4) % 4; pos = b % 1
    # kick every beat
    kt = pos * beat; k = math.sin(2 * math.pi * (50 + 120 * math.exp(-kt * 30)) * kt) * math.exp(-kt * 12) if kt < 0.35 else 0
    # snare on 2 and 4
    st = ((b - 1) % 2) * beat; s = (random.random() * 2 - 1) * math.exp(-st * 18) * 0.5 if st < 0.25 else 0
    # hats on 8ths
    ht = (b * 2 % 1) * beat / 2; h = (random.random() * 2 - 1) * math.exp(-ht * 60) * 0.25
    # bass (saw-ish)
    f = midi(bass[bar]); ph = (t * f) % 1; bs = (2 * ph - 1) * 0.35 * (0.6 + 0.4 * math.exp(-pos * 4))
    # arpeggio 16ths, panned by note
    step = int(b * 4); an = arp[step % len(arp)] + 12 * (bar % 2); at = (b * 4 % 1) * beat / 4
    a = math.sin(2 * math.pi * midi(an) * t) * math.exp(-at * 10) * 0.3; pan = (step % len(arp)) / (len(arp) - 1)
    # pad
    p = sum(math.sin(2 * math.pi * midi(n) * t + n) for n in chords[bar]) * 0.06
    mono = k * 0.9 + s + bs + p
    L[i] = mono + h * 0.8 + a * (1 - pan); R[i] = mono + h * 1.2 + a * pan
peak = max(max(abs(x) for x in L), max(abs(x) for x in R))
g = 30000 / peak
data = b''.join(struct.pack('<hh', int(L[i] * g), int(R[i] * g)) for i in range(N))
hdr = b'RIFF' + struct.pack('<I', 36 + len(data)) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 2, SR, SR * 4, 4, 16) + b'data' + struct.pack('<I', len(data))
open(out, 'wb').write(hdr + data)
print(out, len(data), 'bytes')
