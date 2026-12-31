// Turns raw USB frames of Infiray cameras into temperatures. No Windows code, so it can be tested anywhere.
#pragma once
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <vector>

namespace thermal {

enum Kind { NONE, P_SERIES, T_SERIES };
// P series (P2 Pro and relatives): a gray picture on top, below it one 16-bit value per pixel in 1/64 kelvin.
// T series (T2S+, T3S, ...): 14-bit sensor counts, then 4 rows with the calibration needed to convert them.
struct Format { Kind kind = NONE; int w = 0, h = 0, firstRow = 0, streamH = 0; };

// The size of the video stream is what tells the cameras apart.
inline Format detect(int sw, int sh) {
    static const int sizes[][2] = {{160, 120}, {240, 180}, {256, 192}, {384, 288}, {640, 512}};
    Format f;
    for (auto& s : sizes) {
        if (sw != s[0]) continue;
        if (sh == 2 * s[1] || sh == 2 * s[1] + 2) f = {P_SERIES, s[0], s[1], sh - s[1], sh};
        else if (sh == s[1] + 4 && s[0] != 160) f = {T_SERIES, s[0], s[1], 0, sh};
    }
    return f;
}

struct Frame { int w = 0, h = 0; std::vector<float> t; }; // degrees Celsius

struct TSeries {
    std::vector<float> table; // sensor count -> degrees Celsius

    static float f32(const uint16_t* p) { float f; memcpy(&f, p, 4); return f; }

    // Share of infrared light that passes through the air
    static double air(double humidity, double t, double distance) {
        const double water = sqrt(humidity * exp(1.5587 + 0.06939 * t - 2.7816e-4 * t * t + 6.8455e-7 * t * t * t));
        const double d = -sqrt(distance);
        return 1.9 * exp(d * (0.006569 - 0.002276 * water)) - 0.9 * exp(d * (0.01262 - 0.00667 * water));
    }

    bool build(const uint16_t* raw, int w, int h) {
        const double K = 273.15;
        const uint16_t* m = raw + (size_t)w * h;          // the extra rows
        const uint16_t* cal = m + (w >= 384 ? 3 * w : w); // factory calibration
        const uint16_t* user = cal + 127;                 // settings stored in the camera

        double fpaZero = 7800, fpaScale = 36.0, shift = 390, shiftPerDegree = 7.05;
        if (w == 640) fpaZero = 6867, fpaScale = 33.8;
        if (w == 256) fpaZero = 8617, fpaScale = 37.682, shift = 170, shiftPerDegree = 0;
        const double sensorT = 20.0 - (m[1] - fpaZero) / fpaScale, shutterT = cal[1] / 10.0 - K;
        const double c1 = f32(cal + 3), c2 = f32(cal + 5), c3 = f32(cal + 7), c4 = f32(cal + 9), c5 = f32(cal + 11);

        const double correction = f32(user), reflected = f32(user + 2), airT = f32(user + 4);
        const double humidity = f32(user + 6), emissivity = f32(user + 8), distance = user[10] > 20 ? 20 : user[10];
        if (!(emissivity > 0.01 && emissivity <= 1.0) || !(humidity >= 0) || !(fabs(c1) > 1e-12)) return false;

        const double tau = air(humidity, airT, distance);
        const double stray = (1 - emissivity) * tau * pow(reflected + K, 4) + (1 - tau) * pow(airT + K, 4);
        const double half = c2 / (2 * c1), base = c1 * shutterT * shutterT + c2 * shutterT;
        const double gain = c3 * sensorT * sensorT + c4 * sensorT + c5;
        const double drop = (double)(int)(shift - sensorT * shiftPerDegree), zero = cal[0] - (drop > 0 ? drop : 0);
        const double lens = (distance * 0.85 - 1.125) / 100.0;

        table.resize(16384);
        float last = -K;
        for (int i = 0; i < 16384; i++) {
            const double t = sqrt(fabs(((i - zero) * gain + base) / c1 + half * half)) - half + K;
            const double obj = pow((t * t * t * t - stray) / (emissivity * tau), 0.25) - K;
            const double out = obj + lens * (obj - airT) + correction;
            if (out == out && fabs(out) < 5000) last = (float)out;
            table[i] = last;
        }
        return true;
    }
};

// False when the data can't be temperatures (yet): the frame is too short or the camera is in another mode.
inline bool decode(const Format& f, const uint8_t* data, size_t bytes, Frame& out, TSeries& ts) {
    const size_t n = (size_t)f.w * f.h;
    if (f.kind == NONE || bytes < (size_t)f.w * f.streamH * 2) return false;
    std::vector<uint16_t> raw((size_t)f.w * f.streamH);
    memcpy(raw.data(), data, raw.size() * 2);
    out.w = f.w; out.h = f.h;
    out.t.resize(n);
    if (f.kind == P_SERIES) {
        const uint16_t* p = raw.data() + (size_t)f.w * f.firstRow;
        size_t bad = 0;
        for (size_t i = 0; i < n; i++) {
            out.t[i] = p[i] / 64.0f - 273.15f;
            bad += out.t[i] < -100;
        }
        return bad < n / 10;
    }
    size_t bad = 0;
    for (size_t i = 0; i < n; i++) bad += raw[i] > 16383;
    if (bad > n / 100 || !ts.build(raw.data(), f.w, f.h)) return false; // still sending ordinary video
    for (size_t i = 0; i < n; i++) out.t[i] = ts.table[raw[i] > 16383 ? 16383 : raw[i]];
    return true;
}

// ---------- turning and mirroring ----------
// Points are fractions 0..1. The picture is turned clockwise first, then mirrored.
struct Point { double x, y; };
inline Point toScreen(Point p, int turns, bool mirror) {
    for (int i = 0; i < turns; i++) p = {1 - p.y, p.x};
    if (mirror) p.x = 1 - p.x;
    return p;
}
inline Point toSensor(Point p, int turns, bool mirror) {
    if (mirror) p.x = 1 - p.x;
    for (int i = 0; i < (4 - turns) % 4; i++) p = {1 - p.y, p.x};
    return p;
}
inline Frame orient(const Frame& f, int turns, bool mirror) {
    if (!turns && !mirror) return f;
    Frame o;
    o.w = turns & 1 ? f.h : f.w; o.h = turns & 1 ? f.w : f.h;
    o.t.resize(f.t.size());
    // Where the first pixel comes from, and the steps to the next pixel and the next row
    auto from = [&](int x, int y) {
        const Point p = toSensor({(x + 0.5) / o.w, (y + 0.5) / o.h}, turns, mirror);
        return (ptrdiff_t)(p.y * f.h) * f.w + (ptrdiff_t)(p.x * f.w);
    };
    const ptrdiff_t first = from(0, 0), dx = from(1, 0) - first, dy = from(0, 1) - first;
    for (int y = 0; y < o.h; y++) for (int x = 0; x < o.w; x++) o.t[(size_t)y * o.w + x] = f.t[first + y * dy + x * dx];
    return o;
}
}
