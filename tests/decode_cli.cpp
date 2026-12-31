// Reads one raw frame from stdin, writes the temperatures as floats. Usage: decode_cli width height < frame > temps
#include <stdio.h>
#include <stdlib.h>
#include "../src/thermal.h"
int main(int, char** a) {
    const thermal::Format f = thermal::detect(atoi(a[1]), atoi(a[2]));
    if (!f.kind) return 2;
    std::vector<uint8_t> b((size_t)f.w * f.streamH * 2);
    const size_t n = fread(b.data(), 1, b.size(), stdin);
    thermal::Frame o; thermal::TSeries t;
    if (!thermal::decode(f, b.data(), n, o, t)) return 3;
    fwrite(o.t.data(), 4, o.t.size(), stdout);
}
