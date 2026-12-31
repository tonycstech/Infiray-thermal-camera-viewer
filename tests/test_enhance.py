"""Checks src/enhance.h on a simulated warm keyboard with sensor noise. Writes /tmp/keys.raw for wine_run.sh."""
import os, subprocess, numpy as np
here = os.path.dirname(os.path.abspath(__file__)); cli = '/tmp/enhance_cli'
subprocess.check_call(['g++', '-std=c++17', '-O2', '-Wall', '-pthread', here + '/enhance_cli.cpp', '-o', cli])
def keys(shift=0., over=4):
    """Rotated keys, cooler than the gaps, warmer to the upper right; drawn finer and averaged like a lens does"""
    y, x = np.mgrid[0:192 * over, 0:256 * over] / over; x = x + shift
    u, v = x * .87 + y * .5, -x * .5 + y * .87
    warm = np.clip((x - y + 150) / 380, 0, 1)
    a, b = (u % 52) - 26, (v % 47) - 23.5
    d = np.sqrt(np.maximum(np.abs(a) - 14, 0)**2 + np.maximum(np.abs(b) - 12, 0)**2)
    key = 1 / (1 + np.exp((d - 7.5) * 2.2))
    dish = 1.0 * np.exp(-(a**2 + b**2) / 18) + .9 * (np.hypot(a, b) / 20)**2
    t = (40.5 + 5.5 * warm) * (1 - key) + (37 + 3.6 * warm + dish) * key
    return t.reshape(192, over, 256, over).mean((1, 3))
rng = np.random.default_rng(1)
def raw(t): return np.vstack([np.full((192, 256), 0x8080, '<u2'), ((t + 273.15) * 64).round().astype('<u2')]).tobytes()
def run(frames, k):
    r = subprocess.run([cli, str(k)], input=b''.join(map(raw, frames)), capture_output=True)
    print('  strength', k, r.stderr.decode().strip()); return np.frombuffer(r.stdout, '<f4').reshape(192, 256)
def noise(t): return t + rng.normal(0, .08, t.shape) + stripes
stripes = rng.normal(0, .02, (1, 256))
truth = keys(); still = [noise(truth) for _ in range(40)]
flat = np.hypot(*np.gradient(truth)) < .06; edge = np.hypot(*np.gradient(truth)) > .8
rms = lambda e: float(np.sqrt((e**2).mean()))
before = rms((still[-1] - truth)[flat]); steep = np.hypot(*np.gradient(still[-1]))[edge].mean()
for k in (1, 2):
    o = run(still, k); after = rms((o - truth)[flat]); s = np.hypot(*np.gradient(o))[edge].mean()
    print('  noise in flat areas %.3f -> %.3f C, edge steepness x%.2f' % (before, after, s / steep))
    assert after < before * .5 and s > steep * 1.05
    moving = [noise(keys(i * 1.5)) for i in range(20)]; end = keys(19 * 1.5) # no trails behind moving things
    m = run(moving, k); print('  moving: error %.3f C, still picture: %.3f C' % (rms(m - end), rms(o - truth)))
    assert rms(m - end) < rms(o - truth) * 1.35
assert np.array_equal(run(still[:3], 0), (np.round((still[2] + 273.15) * 64) / 64 - 273.15).astype('f4')) or np.abs(run(still[:3], 0) - still[2]).max() < .01
with open('/tmp/keys.raw', 'wb') as f:
    for i in range(150): f.write(raw(noise(truth)))
print('ok')
