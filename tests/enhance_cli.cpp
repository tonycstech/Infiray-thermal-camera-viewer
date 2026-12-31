// Runs the enhancement on raw P2 Pro frames. Usage: enhance_cli strength < frames.raw > floats (last frame); time on stderr
#include <stdio.h>
#include <stdlib.h>
#include <chrono>
#include "../src/enhance.h"
int main(int, char** a) {
    const thermal::Format f = thermal::detect(256, 384);
    std::vector<uint8_t> b(256 * 384 * 2);
    thermal::Frame in, out; thermal::TSeries t; enhance::Enhancer e;
    double ms = 0; int n = 0;
    while (fread(b.data(), 1, b.size(), stdin) == b.size() && thermal::decode(f, b.data(), b.size(), in, t)) {
        const auto s = std::chrono::steady_clock::now();
        out = e.run(in, atoi(a[1]));
        ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s).count(); n++;
    }
    fwrite(out.t.data(), 4, out.t.size(), stdout);
    fprintf(stderr, "%.2f ms per picture\n", ms / n);
}
