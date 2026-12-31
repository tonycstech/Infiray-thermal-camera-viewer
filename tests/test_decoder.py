"""Checks src/thermal.h for the P2 Pro format. Needs numpy and g++. The T series format has no test yet."""
import subprocess, os, numpy as np
from fake_frames import frame, scene
here = os.path.dirname(os.path.abspath(__file__)); cli = '/tmp/decode_cli'
subprocess.check_call(['g++', '-std=c++17', '-O2', '-Wall', here + '/decode_cli.cpp', '-o', cli])
def run(w, h, data): return subprocess.run([cli, str(w), str(h)], input=data, capture_output=True)
for gap in (0, 2):
    r = run(256, 384 + gap, frame(5, gap)); assert r.returncode == 0
    d = np.abs(np.frombuffer(r.stdout, '<f4') - scene(256, 192, 5).ravel()).max()
    print('256x%d: largest difference from the scene %.4f C' % (384 + gap, d)); assert d < .01
known = np.full((384, 256), 19082, '<u2'); known[200, 7] = 23882             # 25.006 C and 100.006 C
t = np.frombuffer(run(256, 384, known.tobytes()).stdout, '<f4').reshape(192, 256)
assert abs(t[0, 0] - 25.006) < .001 and abs(t[8, 7] - 100.006) < .001
assert run(640, 480, b'').returncode == 2                         # ordinary webcam
assert run(256, 384, b'\x10\x80' * 100).returncode == 3           # cut-off frame
assert run(256, 384, bytes(256 * 384 * 2)).returncode == 3        # empty frame
print('ok')
