// Checks src/tone.h: g++ -std=c++17 -O2 tests/test_tone.cpp -o /tmp/tone && /tmp/tone
#include <stdio.h>
#include <stdlib.h>
#include "../src/tone.h"
static void need(bool ok, const char* what) { if (!ok) { printf("FAILED: %s\n", what); exit(1); } }
int main() {
    std::vector<float> board(256 * 192); // 24 to 45 degrees and a 300 degree spot
    for (size_t i = 0; i < board.size(); i++) board[i] = 24 + 21.f * (i % 256) / 255 + 0.08f * (rand() % 100) / 100;
    for (int y = 90; y < 98; y++) for (int x = 100; x < 110; x++) board[y * 256 + x] = 300;
    const float lo = 24, hi = 300;
    float before = 0;
    for (float amount : {0.f, .5f, .75f, .92f}) {
        Tone t;
        t.update(board, lo, hi, amount, 1);
        float last = -1, steep = 0;
        for (int i = 0; i <= 20000; i++) {
            const float c = t.color(i / 20000.f);
            need(c >= last, "hotter is never lower on the scale");
            if (i) steep = std::max(steep, (c - last) * 20000 / (hi - lo));
            last = c;
            if (amount == 0) need(fabsf(c - i / 20000.f) < 1e-4f, "even scale unchanged");
        }
        for (int i = 0; i <= 100; i++) need(fabsf(t.color(t.temperature(i / 100.f)) - i / 100.f) < 2e-3f, "labels fit the colors");
        need(t.color(0) == 0 && t.color(1) == 1, "ends");
        need(steep < 0.27f, "at least 4 degrees per whole scale");
        const float share = t.color((45 - lo) / (hi - lo));
        printf("amount %.2f: the board from 24 to 45 C gets %.0f%% of the colors\n", amount, share * 100);
        need(share > before, "more with every step");
        before = share;
    }
    std::vector<float> flat(1000, 25.f);
    Tone t;
    t.update(flat, 23, 27, .92f, 1);
    need(fabsf(t.color(.5f) - .5f) < .02f, "even surface stays calm");
    puts("ok");
}
