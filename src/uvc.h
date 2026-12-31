// USB video class basics: finds the picture format in the USB descriptors and joins packets to frames.
// No Windows code, so it can be tested anywhere.
#pragma once
#include <stdint.h>
#include <string.h>
#include <vector>
#include "thermal.h"

namespace uvc {

struct Alt { uint8_t number, endpoint; bool iso; int bytes, every; }; // bytes per packet; one packet every n microframes
struct Size { int format, frame, w, h; uint32_t interval; bool twoBytes; };
struct Camera {
    int version = 0x100, control = -1, stream = -1; // interface numbers
    std::vector<Size> sizes;
    std::vector<Alt> alts;
    int best = -1;                                  // index in sizes of the stream with temperatures
    thermal::Format format;
};
inline int u16(const uint8_t* p) { return p[0] | p[1] << 8; }
inline uint32_t u32(const uint8_t* p) { return u16(p) | (uint32_t)u16(p + 2) << 16; }
inline void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }

inline Camera parse(const uint8_t* d, size_t n) {
    Camera c;
    int number = -1, alt = 0, sub = 0, format = 0;
    bool video = false, two = false;
    for (size_t i = 0; i + 2 <= n && d[i] >= 2 && i + d[i] <= n; i += d[i]) {
        const uint8_t* p = d + i;
        const int len = p[0], type = p[1];
        if (type == 4 && len >= 9) { // interface
            number = p[2]; alt = p[3]; video = p[5] == 14; sub = p[6];
            if (video && sub == 1 && c.control < 0) c.control = number;
            if (video && sub == 2 && c.stream < 0) c.stream = number;
        } else if (!video) continue;
        else if (type == 0x24 && sub == 1 && len >= 5 && p[2] == 1) c.version = u16(p + 3);
        else if (sub != 2 || number != c.stream) continue;
        else if (type == 0x24 && len >= 22 && p[2] == 4) { // uncompressed format
            format = p[3];
            two = !memcmp(p + 5, "YUY2", 4) || !memcmp(p + 5, "UYVY", 4) || !memcmp(p + 5, "Y16 ", 4) || p[21] == 16;
        } else if (type == 0x24 && len >= 3 && (p[2] == 6 || p[2] == 0x10)) { format = p[3]; two = false; }
        else if (type == 0x24 && len >= 26 && p[2] == 5) { // its picture sizes
            const Size s = {format, p[3], u16(p + 5), u16(p + 7), u32(p + 21), two};
            c.sizes.push_back(s);
            const thermal::Format f = two ? thermal::detect(s.w, s.h) : thermal::Format();
            if (f.kind && c.best < 0) { c.best = (int)c.sizes.size() - 1; c.format = f; }
        } else if (type == 5 && len >= 7 && (p[2] & 0x80)) { // endpoint
            const int m = u16(p + 4), kind = p[3] & 3;
            if (kind == 1) c.alts.push_back({(uint8_t)alt, p[2], true, (m & 0x7FF) * (1 + (m >> 11 & 3)), 1 << ((p[6] ? p[6] - 1 : 0) & 15)});
            if (kind == 2) c.alts.push_back({(uint8_t)alt, p[2], false, m & 0x7FF, 1});
        }
    }
    return c;
}

// The smallest setting that is large enough for what the camera asked for, or the largest one
inline const Alt* choose(const Camera& c, uint32_t payload) {
    const Alt* a = NULL;
    for (auto& x : c.alts) {
        if (!x.iso) return &x;
        if (!a) { a = &x; continue; }
        const bool ok = payload && (uint32_t)x.bytes >= payload, had = payload && (uint32_t)a->bytes >= payload;
        if (ok ? !had || x.bytes < a->bytes : !had && x.bytes > a->bytes) a = &x;
    }
    return a;
}

inline size_t probeSize(int version) { return version >= 0x150 ? 48 : version >= 0x110 ? 34 : 26; }

// Joins payloads to frames. Each payload starts with a header whose lowest bit flips with every frame.
class Joiner {
    std::vector<uint8_t> b;
    size_t used = 0;
    int id = -1;
    bool bad = false;
public:
    int broken = 0;
    explicit Joiner(size_t frame) : b(frame) {}
    template <class F> void push(const uint8_t* p, size_t n, F done) {
        if (n < 2 || p[0] < 2 || p[0] > n) return;
        const int flags = p[1];
        auto finish = [&] {
            if (used == b.size() && !bad) done(b.data(), b.size());
            else if (used) broken++;
            used = 0; bad = false;
        };
        if (id >= 0 && (flags & 1) != id) finish();
        id = flags & 1;
        if (flags & 0x40) bad = true;
        const size_t k = n - p[0];
        if (k > b.size() - used) bad = true; // more than a frame: the end was lost
        else { if (k) memcpy(b.data() + used, p + p[0], k); used += k; }
        if (flags & 2) finish();
    }
    void lost() { if (used) bad = true; }
};
}
