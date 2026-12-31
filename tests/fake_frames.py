"""Makes raw frames like a P2 Pro sends. Usage: fake_frames.py frames out.raw [spikes | WxH]
With "spikes" the hottest part jumps up for a moment now and then."""
import sys, numpy as np
SPIKES = {}  # frame: extra degrees
def scene(w, h, k):
    """A warm circuit board: ICs, a hot resistor that heats up and cools, a cold corner. Celsius."""
    y, x = np.mgrid[0:h, 0:w]; x = x / w; y = y / h
    t = 24 + 3 * x + 2 * y
    def chip(cx, cy, sx, sy, dt):
        d = np.maximum(np.abs(x - cx) / sx, np.abs(y - cy) / sy)
        return dt / (1 + np.exp((d - 1) * 14)) + dt * .25 * np.exp(-((x - cx)**2 + (y - cy)**2) / .02)
    t += chip(.35, .40, .10, .13, 22) + chip(.72, .30, .05, .07, 12) + chip(.60, .72, .13, .06, 9)
    t += chip(.80, .74, .022, .05, SPIKES.get(k, 20) if SPIKES else 45 + 18 * np.sin(k / 40))
    t -= 9 * np.exp(-((x - .08)**2 + (y - .9)**2) / .01)
    return t + np.random.default_rng(k).normal(0, .06, t.shape)
def frame(k, gap=0, w=256, h=192):
    t = scene(w, h, k)
    gray = np.clip((t - t.min()) / np.ptp(t) * 255, 0, 255).astype('<u2') | 0x8000
    return np.vstack([gray, np.zeros((gap, w), '<u2'), ((t + 273.15) * 64).round().astype('<u2')]).tobytes()
if __name__ == '__main__':
    size = [int(v) for v in sys.argv[3].split('x')] if len(sys.argv) > 3 and 'x' in sys.argv[3] else [256, 192]
    if sys.argv[3:] == ['spikes']:
        for start, length, top in ((40, 12, 30), (110, 2, 45), (170, 30, 26), (230, 5, 60)):
            for k in range(start, start + length): SPIKES[k] = top
    with open(sys.argv[2], 'wb') as o:
        for k in range(int(sys.argv[1])): o.write(frame(k, 0, *size))
