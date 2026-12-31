// Decides how many colors each temperature gets. An even scale gives one very hot spot nearly all of them and
// the rest of the picture looks like one color. This gives more colors to temperatures that fill more of the picture.
// Hotter always stays hotter on the scale. No Windows code, so it can be tested anywhere.
#pragma once
#include <math.h>
#include <algorithm>
#include <vector>

class Tone {
public:
    enum { N = 4096 };
    Tone() : at(N + 1) { even(at); }

    // Temperatures lo to hi get the whole scale. amount: 0 even scale ... 1 only by how common temperatures are.
    // speed: 1 at once, less to glide there over several pictures.
    void update(const std::vector<float>& t, float lo, float hi, float amount, float speed) {
        std::vector<float> want(N + 1);
        even(want);
        const float range = std::max(0.01f, hi - lo);
        if (amount > 0 && !t.empty()) {
            std::vector<double> sum(N + 1);
            for (float v : t) sum[1 + (int)std::min(N - 1.f, std::max(0.f, (v - lo) / range * N))]++;
            for (int i = 0; i < N; i++) sum[i + 1] += sum[i];
            // Share of every step, smoothed over 1 degree. The root keeps a large plain background from taking it all.
            const int r = std::min(N / 4, std::max(1, (int)(0.5f / range * N)));
            std::vector<double> share(N);
            double all = 0;
            for (int i = 0; i < N; i++) {
                const int a = std::max(0, i - r), b = std::min((int)N, i + r + 1);
                all += share[i] = sqrt((sum[b] - sum[a]) / (b - a));
            }
            // The whole scale covers at least 4 degrees, so noise does not turn colorful
            const double most = std::min(1.0, (double)range / N / 4);
            for (double& s : share) s /= all;
            for (int k = 0; k < 12; k++) {
                double over = 0, open = 0;
                for (double& s : share) { if (s > most) { over += s - most; s = most; } else if (s < most) open += s; }
                if (over < 1e-6 || open < 1e-9) break;
                for (double& s : share) if (s < most) s *= 1 + over / open;
            }
            double total = 0;
            for (double& s : share) { s = std::min(s, most); total += s; }
            const double rest = std::max(0.0, 1 - total) / N;
            double run = 0;
            for (int i = 0; i < N; i++) {
                run += share[i] + rest;
                want[i + 1] = (float)((1 - amount) * (i + 1) / N + amount * std::min(1.0, run));
            }
            want[N] = 1;
        }
        for (int i = 0; i <= N; i++) at[i] += (want[i] - at[i]) * speed;
    }
    // Place on the temperature scale (0..1) -> place on the color scale (0..1), and back
    float color(float x) const {
        const float p = std::min(1.f, std::max(0.f, x)) * N;
        const int i = std::min(N - 1, (int)p);
        return at[i] + (at[i + 1] - at[i]) * (p - i);
    }
    float temperature(float c) const {
        const int i = std::min(N - 1, std::max(0, (int)(std::upper_bound(at.begin(), at.end(), c) - at.begin()) - 1));
        const float d = at[i + 1] - at[i];
        return std::min(1.f, (i + (d > 1e-9f ? std::min(1.f, std::max(0.f, (c - at[i]) / d)) : 0)) / N);
    }
private:
    std::vector<float> at;
    static void even(std::vector<float>& v) { for (int i = 0; i <= N; i++) v[i] = (float)i / N; }
};
