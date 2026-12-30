# Infiray Viewer

Shows the live picture and temperatures of an Infiray P2 Pro USB thermal camera in a window for OBS. Windows 7 or later, 64-bit.

- `build.sh` builds `build/Infiray-Viewer.exe` on Linux with `g++-mingw-w64-x86-64`.
- `src/thermal.h` turns raw frames into temperatures, `src/link.h` reads the camera, `src/main.cpp` is the window.
- `src/usbk.h` and `src/uvc.h` read the camera through libusbK. `src/libusbk/` has the header files of
  https://github.com/mcuee/libusbk (BSD license, included there); `libusbK.dll` itself comes with the driver.
- `tests/test_decoder.py` checks the P2 Pro temperatures. `tests/fakecam.cpp` (webcam) and
  `tests/fakeusbk.cpp` (libusbK) are simulated P2 Pros and
  `tests/wine_run.sh` runs the program with it in Wine.

Settings are kept in `Infiray config.ini` next to the program, saved pictures in `Pictures`.
`Help` shows the version and switches `camera-log.txt` on (off by default).

Keys: G graph, N readings, P colors, L lock color scale, H hold, S save picture, R turn, M mirror, F Fahrenheit,
X window size (camera size, double), C clear graph, T always on top, F11 or double click hide title bar and menu. Click the picture to move the spot.

The graph writes the temperature on each peak (on each low when it shows the coldest point).

## Cameras
- P2 Pro: 256x192 pixels. It sends 1/64 kelvin per pixel, already corrected with the settings stored in the camera.
  It calibrates (clicks) on its own; this program can't trigger that or change its emissivity or range.
  Works as a webcam (standard Windows driver) and with the libusbK driver that the Infiray software installs.
  The libusbK way works on a real P2 Pro; the webcam way was tested with a simulated camera only.
- T2S+, T3S and relatives: included but never tried, neither with a camera nor with test data.
  The conversion follows https://github.com/stawel/ht301_hacklib (GPL-3.0).
- P3, P1: not supported. They are not webcams and use their own USB protocol.

The P2 Pro format is described in https://github.com/LeoDJ/P2Pro-Viewer.

`src/web.h` serves the overlay at http://127.0.0.1:6163/ (`/image`, `/readings` and `/graph` show one panel) for an
OBS Browser source. It listens on this computer only.
![Infiray Viewer preview](graph-peaks-simulated.png)
