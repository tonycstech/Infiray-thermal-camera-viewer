// Makes the shown picture calmer and crisper. Only for the eye: readings are taken from the untouched temperatures.
// No Windows code, so it can be tested anywhere.
#pragma once
#include <math.h>
#include <algorithm>
#include <thread>
#include <vector>
#include "thermal.h"

namespace enhance {

// Runs work(first, end) over all rows. Pictures of the larger cameras are shared among up to 4 threads.
template <class F> void rows(int w, int h, F work) {
    const int n = w * h < 90000 ? 1 : std::min(4, std::max(1, (int)std::thread::hardware_concurrency()));
    std::thread t[4];
    int started = 0;
    try { for (; started < n - 1; started++) t[started] = std::thread(work, h * started / n, h * (started + 1) / n); } catch (...) {}
    work(h * started / n, h);
    for (int i = 0; i < started; i++) t[i].join();
}

class Enhancer {
    int w = 0, h = 0, level = 0;
    float noise = 0;             // of one pixel, in degrees
    std::vector<float> mean, a, b, c;

    // How grainy the picture is: typical bend between neighbors, which edges hardly influence
    float measure(const std::vector<float>& t) {
        std::vector<float> d;
        for (int y = 1; y < h; y += 3) for (int x = 1 + y % 2; x + 1 < w; x += 3) {
            const float* p = &t[(size_t)y * w + x];
            d.push_back(fabsf(p[-1] - 2 * p[0] + p[1]));
        }
        if (d.empty()) return 0.05f;
        std::nth_element(d.begin(), d.begin() + d.size() / 2, d.end());
        return std::min(0.4f, std::max(0.02f, d[d.size() / 2] * 1.4826f / 2.449f));
    }
    // Weighted sum of neighbors, first along rows and then along columns
    void blur(const std::vector<float>& in, std::vector<float>& out, const float* k, int r) {
        c.resize(in.size()); out.resize(in.size());
        rows(w, h, [&](int y0, int y1) { for (int y = y0; y < y1; y++) for (int x = 0; x < w; x++) {
            float s = 0;
            for (int i = -r; i <= r; i++) s += k[i + r] * in[(size_t)y * w + std::min(w - 1, std::max(0, x + i))];
            c[(size_t)y * w + x] = s;
        } });
        rows(w, h, [&](int y0, int y1) { for (int y = y0; y < y1; y++) {
            float* o = &out[(size_t)y * w];
            std::fill(o, o + w, 0.f);
            for (int i = -r; i <= r; i++) {
                const float* p = &c[(size_t)std::min(h - 1, std::max(0, y + i)) * w];
                for (int x = 0; x < w; x++) o[x] += k[i + r] * p[x];
            }
        } });
    }

public:
    void reset() { w = 0; }

    // strength: 1 normal, 2 strong
    thermal::Frame run(const thermal::Frame& f, int strength) {
        thermal::Frame o = f;
        if (f.w < 8 || f.h < 8 || strength < 1) { reset(); return o; }
        const size_t n = f.t.size();
        const float now = measure(f.t);
        if (w != f.w || h != f.h || level != strength) { w = f.w; h = f.h; level = strength; mean = f.t; noise = now; }
        noise += (now - noise) * 0.1f;

        // 1. Average over time where nothing moves. A real change shows in all pixels around it, grain does not.
        static const float third[3] = {1 / 3.f, 1 / 3.f, 1 / 3.f};
        a.resize(n);
        for (size_t i = 0; i < n; i++) a[i] = f.t[i] - mean[i];
        blur(a, b, third, 1);
        const float still = strength == 2 ? 0.14f : 0.22f, from = noise * 0.8f, to = noise * 2.2f;
        for (size_t i = 0; i < n; i++) {
            const float m = std::min(1.f, std::max(0.f, (fabsf(b[i]) - from) / (to - from)));
            mean[i] += (f.t[i] - mean[i]) * (still + (1 - still) * m);
        }

        // 2. Smooth over similar neighbors only, so edges stay
        const float same = noise * (strength == 2 ? 3.2f : 2.4f), step = 64 / (same * 3);
        float like[66];
        for (int i = 0; i < 66; i++) { const float d = i * 3 / 64.f; like[i] = i >= 64 ? 0 : expf(-d * d / 2); }
        float near_[25];
        for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) near_[(y + 2) * 5 + x + 2] = expf(-(x * x + y * y) / 3.4f);
        rows(w, h, [&](int y0, int y1) { for (int y = y0; y < y1; y++) for (int x = 0; x < w; x++) {
            const float v = mean[(size_t)y * w + x];
            float s = 0, k = 0;
            for (int j = -2; j <= 2; j++) {
                const float* row = &mean[(size_t)std::min(h - 1, std::max(0, y + j)) * w];
                for (int i = -2; i <= 2; i++) {
                    const float q = row[std::min(w - 1, std::max(0, x + i))];
                    const float g = near_[(j + 2) * 5 + i + 2] * like[(int)std::min(65.f, fabsf(q - v) * step)];
                    s += g * q; k += g;
                }
            }
            a[(size_t)y * w + x] = s / k;
        } });

        // 3. Bring out edges and fine detail, but only a little past the values around them
        static const float soft[7] = {0.0366f, 0.1113f, 0.2167f, 0.2708f, 0.2167f, 0.1113f, 0.0366f};
        blur(a, b, soft, 3);
        const float gain = strength == 2 ? 2.0f : 1.1f, past = strength == 2 ? 0.22f : 0.12f, core = noise * 0.25f;
        rows(w, h, [&](int y0, int y1) { for (int y = y0; y < y1; y++) for (int x = 0; x < w; x++) {
            const size_t i = (size_t)y * w + x;
            float lo = a[i], hi = a[i];
            for (int j = std::max(0, y - 1); j <= std::min(h - 1, y + 1); j++)
                for (int q = std::max(0, x - 1); q <= std::min(w - 1, x + 1); q++) {
                    const float v = a[(size_t)j * w + q];
                    lo = std::min(lo, v); hi = std::max(hi, v);
                }
            float d = a[i] - b[i];
            d = d > core ? d - core : d < -core ? d + core : 0; // leftover grain is not detail
            const float extra = (hi - lo) * past;
            o.t[i] = std::min(hi + extra, std::max(lo - extra, a[i] + gain * d));
        } });
        return o;
    }
};

// Weights of the four source pixels around a point, f = distance behind the second one (Mitchell-Netravali)
inline void cubic(float f, float* k) {
    auto in = [](float x) { return (7 * x * x * x - 12 * x * x + 16 / 3.f) / 6; };
    auto out = [](float x) { return (-7 / 3.f * x * x * x + 12 * x * x - 20 * x + 32 / 3.f) / 6; };
    k[0] = out(1 + f); k[1] = in(f); k[2] = in(1 - f); k[3] = out(2 - f);
}
}
