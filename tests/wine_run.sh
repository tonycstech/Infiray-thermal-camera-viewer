#!/bin/sh
# Runs the viewer in Wine with the simulated camera and takes screenshots.
# Runs at the same time need their own WINEPREFIX each, or their windows share one screen.
# Mode: one of fakecam.cpp, or usbk- and one of fakeusbk.cpp.
# VIEWER_ARGS=FILE:640x1024:Z:/tmp/x.raw shows recorded frames of any supported size instead.
# Usage: wine_run.sh folder-with-exe-and-fake-mf.dll frames.raw mode name ["xdotool commands" ...]
cd "$1"; export FAKECAM_FILE="Z:$2" FAKECAM_MODE="${3#usbk-}" FAKEUSB_MODE="${3#usbk-}"; case "$3" in usbk-*) FAKECAM_MODE=none;; esac; export WINEDLLOVERRIDES="mf=n" WINEDEBUG=${WINEDEBUG:--all}; N="$4"; shift 4
wine Infiray-Viewer.exe $VIEWER_ARGS & P=$!
sleep 6; i=0; import -window root "$N-0.png"
for c in "$@"; do i=$((i+1)); eval "$c"; sleep 1.5; import -window root "$N-$i.png"; done
W=$(xdotool search --name 'Infiray Viewer' | tail -1); echo "title: $(xdotool getwindowname $W)"
wine taskkill /im Infiray-Viewer.exe >/dev/null; for i in 1 2 3 4 5 6 7 8; do sleep 0.5; kill -0 $P 2>/dev/null || break; done; kill $P 2>/dev/null && echo "had to be killed" || echo "closed by itself"
