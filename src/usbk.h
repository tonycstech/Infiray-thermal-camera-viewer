// Reads a USB video camera through the libusbK driver, for cameras that Windows does not list as a webcam
// because their maker's software replaced the driver. libusbK.dll comes with that driver.
#pragma once
#include <windows.h>
#include <memory>
#include <string>
#include <vector>
#include <sal.h>
#ifndef __in // the header uses Microsoft's notes on parameters
#define __in
#define __out
#define USBK_NOTES
#endif
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunknown-pragmas"
#include "libusbk/libusbk.h"
#pragma GCC diagnostic pop
#ifdef USBK_NOTES // the C++ library uses these names itself
#undef __in
#undef __out
#endif
#include "uvc.h"

namespace usbk {

struct Api {
#define F(n) decltype(&::n) n = NULL;
#define ALL F(LstK_Init) F(LstK_Free) F(LstK_MoveNext) F(UsbK_Init) F(UsbK_Free) F(UsbK_ClaimInterface) F(UsbK_ReleaseInterface) \
    F(UsbK_SetAltInterface) F(UsbK_GetDescriptor) F(UsbK_ControlTransfer) F(UsbK_ReadPipe) F(UsbK_AbortPipe) F(UsbK_ResetPipe) \
    F(UsbK_IsoReadPipe) F(UsbK_SetPipePolicy) F(UsbK_GetOverlappedResult)
    ALL
#undef F
    bool ok = false;
    Api() {
        HMODULE h = LoadLibraryW((dir(true) + L"libusbK.dll").c_str());
        if (!h) h = LoadLibraryW((dir(false) + L"libusbK.dll").c_str()); // or next to the program
        if (!h) return;
        ok = true;
#define F(n) n = (decltype(n))(void*)GetProcAddress(h, #n); ok = ok && n;
        ALL
#undef F
#undef ALL
    }
    static std::wstring dir(bool system) {
        std::vector<wchar_t> p(32768);
        if (system) { GetSystemDirectoryW(p.data(), (UINT)p.size()); return std::wstring(p.data()) + L"\\"; }
        GetModuleFileNameW(NULL, p.data(), (DWORD)p.size());
        const std::wstring f = p.data();
        return f.substr(0, f.find_last_of(L'\\') + 1);
    }
};
inline Api& api() { static Api a; return a; }

inline bool thermalId(int vid, int pid) {
    return (vid == 0x0BDA && (pid == 0x5830 || pid == 0x5840)) || (vid == 0x3474 && pid == 0x4281);
}

// The list has to stay open while its devices are used
struct List {
    KLST_HANDLE h = NULL;
    std::vector<KLST_DEVINFO_HANDLE> cams;
    List() {
        if (!api().ok || !api().LstK_Init(&h, KLST_FLAG_NONE)) { h = NULL; return; }
        KLST_DEVINFO_HANDLE d = NULL;
        while (api().LstK_MoveNext(h, &d))
            if (d && d->Connected && thermalId(d->Common.Vid, d->Common.Pid)) cams.push_back(d);
    }
    ~List() { if (h) api().LstK_Free(h); }
    List(const List&) = delete;
};

// One read that is waiting for the camera
struct Read {
    OVERLAPPED ov = {};
    std::vector<BYTE> data, ctx; // ctx holds a KISO_CONTEXT with its packets
    bool pending = false;
    KISO_CONTEXT* iso() { return (KISO_CONTEXT*)ctx.data(); }
    Read() { ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL); }
    ~Read() { CloseHandle(ov.hEvent); }
    Read(const Read&) = delete;
};

class Device {
    KUSB_HANDLE h = NULL;
    int claimed = -1;
public:
    uvc::Camera cam;
    std::vector<BYTE> descriptor;
    const uvc::Alt* alt = NULL;
    uint32_t payload = 0;
    std::vector<std::unique_ptr<Read>> reads;
    const char* step = ""; // what failed

    ~Device() { close(); }
    bool open(KLST_DEVINFO_HANDLE d) {
        Api& a = api();
        step = "open";
        if (!a.UsbK_Init(&h, d)) { h = NULL; return false; }
        UINT ms = 2000;
        a.UsbK_SetPipePolicy(h, 0, PIPE_TRANSFER_TIMEOUT, sizeof ms, &ms);
        step = "read descriptor";
        descriptor.resize(8192);
        UINT n = 0;
        if (!a.UsbK_GetDescriptor(h, 2, 0, 0, descriptor.data(), (UINT)descriptor.size(), &n)) return false;
        descriptor.resize(n);
        cam = uvc::parse(descriptor.data(), n);
        return true;
    }
    bool control(BYTE type, BYTE req, USHORT value, USHORT index, BYTE* p, USHORT n) {
        WINUSB_SETUP_PACKET s = {type, req, value, index, n};
        UINT done = 0;
        return api().UsbK_ControlTransfer(h, s, p, n, &done, NULL);
    }
    // ---------- settings inside the P2 Pro ----------
    // Vendor requests as described in https://github.com/LeoDJ/P2Pro-Viewer and https://github.com/mbuesch/p2pro-rs.
    // False when it takes too long, the camera reports an error, or "stop" is set.
    bool ready(HANDLE stop, DWORD ms) {
        for (const DWORD t = GetTickCount();;) {
            BYTE b = 0xFF;
            if (!control(0xC1, 0x44, 0x78, 0x0200, &b, 1)) return false;
            if (!(b & 3)) return true;
            if (b & 0xFC) { SetLastError(ERROR_GEN_FAILURE); return false; }
            if (GetTickCount() - t > ms) { SetLastError(ERROR_TIMEOUT); return false; }
            if (WaitForSingleObject(stop, 5) == WAIT_OBJECT_0) { SetLastError(ERROR_OPERATION_ABORTED); return false; }
        }
    }
    enum { GAIN = 5 }; // 1 high: sensitive, up to about 120 C. 0 low: up to 550 C.
    bool property(int code, int which, int value, int bytes, HANDLE stop, DWORD ms) {
        BYTE a[8] = {(BYTE)code, (BYTE)(code >> 8), 0, (BYTE)which, 0, 0, (BYTE)(value >> 8), (BYTE)value}, b[8] = {};
        b[7] = (BYTE)bytes;
        return control(0x41, 0x45, 0x78, 0x9D00, a, 8) && control(0x41, 0x45, 0x78, 0x1D08, b, 8) && ready(stop, ms);
    }
    int getProperty(int which, HANDLE stop) { // -1 when it can't be read
        BYTE r[2] = {};
        if (!property(0x8514, which, 0, 2, stop, 3000) || !control(0xC1, 0x44, 0x78, 0x1D10, r, 2)) return -1;
        return r[0] << 8 | r[1];
    }
    bool setProperty(int which, int value, HANDLE stop) { return property(0xC514, which, value, 0, stop, 15000); }

    // Asks for the picture size with temperatures and starts the stream
    bool start(std::string& note) {
        Api& a = api();
        const uvc::Size& z = cam.sizes[cam.best];
        step = "claim interface";
        if (!a.UsbK_ClaimInterface(h, (UCHAR)cam.stream, FALSE)) return false;
        claimed = cam.stream;
        a.UsbK_SetAltInterface(h, (UCHAR)cam.stream, FALSE, 0);
        BYTE p[48] = {};
        const USHORT n = (USHORT)uvc::probeSize(cam.version), i = (USHORT)cam.stream;
        p[0] = 1; p[2] = (BYTE)z.format; p[3] = (BYTE)z.frame;
        uvc::put32(p + 4, z.interval);
        step = "ask for picture size";
        if (!control(0x21, 0x01, 0x100, i, p, n)) return false;
        step = "read answer";
        if (!control(0xA1, 0x81, 0x100, i, p, n)) return false;
        for (int k = 0; k < n; k++) { char b[4]; snprintf(b, sizeof b, "%02X ", p[k]); note += b; }
        step = "size refused";
        if (p[2] != z.format || p[3] != z.frame) { SetLastError(ERROR_NOT_SUPPORTED); return false; }
        payload = uvc::u32(p + 22);
        step = "set picture size";
        if (!control(0x21, 0x01, 0x200, i, p, n)) return false;
        step = "find stream";
        alt = uvc::choose(cam, payload);
        if (!alt || alt->bytes <= 0) { SetLastError(ERROR_NOT_FOUND); return false; }
        step = "start stream";
        if (alt->iso || alt->number) if (!a.UsbK_SetAltInterface(h, (UCHAR)cam.stream, FALSE, alt->number)) return false;
        a.UsbK_ResetPipe(h, alt->endpoint);
        if (alt->iso) { UCHAR on = 1; a.UsbK_SetPipePolicy(h, alt->endpoint, ISO_ALWAYS_START_ASAP, sizeof on, &on); }
        step = "read stream";
        // Enough waiting reads for about 1/8 second, so the camera never finds none
        const int packets = max(8, 64 / alt->every / 8 * 8);
        // One bulk read is one payload
        const uint32_t want = payload >= 512 && payload <= (4u << 20) ? payload : 1u << 20;
        const int count = alt->iso ? 16 : max(4, min(48, (int)((768u << 10) / want)));
        for (int k = 0; k < count; k++) {
            auto r = std::make_unique<Read>();
            if (alt->iso) {
                r->data.resize((size_t)packets * alt->bytes);
                r->ctx.resize(sizeof(KISO_CONTEXT) + packets * sizeof(KISO_PACKET));
            } else r->data.resize((want + alt->bytes - 1) / alt->bytes * alt->bytes);
            reads.push_back(std::move(r));
        }
        for (auto& r : reads) if (!submit(*r)) return false;
        return true;
    }
    bool submit(Read& r) {
        ResetEvent(r.ov.hEvent);
        const HANDLE e = r.ov.hEvent;
        r.ov = {};
        r.ov.hEvent = e;
        BOOL ok;
        if (alt->iso) {
            KISO_CONTEXT* c = r.iso();
            const int n = (int)((r.ctx.size() - sizeof *c) / sizeof(KISO_PACKET));
            memset(c, 0, r.ctx.size());
            c->NumberOfPackets = (SHORT)n;
            for (int i = 0; i < n; i++) c->IsoPackets[i].Offset = i * alt->bytes;
            ok = api().UsbK_IsoReadPipe(h, alt->endpoint, r.data.data(), (UINT)r.data.size(), &r.ov, c);
        } else ok = api().UsbK_ReadPipe(h, alt->endpoint, r.data.data(), (UINT)r.data.size(), NULL, &r.ov);
        return r.pending = ok || GetLastError() == ERROR_IO_PENDING;
    }
    // Hands the payloads of a finished read to f. False when the read failed.
    template <class F> bool finish(Read& r, F f, int& badPackets) {
        UINT n = 0;
        r.pending = false;
        if (!api().UsbK_GetOverlappedResult(h, &r.ov, &n, TRUE)) return false;
        if (!alt->iso) { f(r.data.data(), n); return true; }
        const KISO_CONTEXT* c = r.iso();
        for (int i = 0; i < c->NumberOfPackets; i++) {
            const KISO_PACKET& p = c->IsoPackets[i];
            if (p.Status) { badPackets++; f(NULL, 0); }
            else if (p.Length && p.Offset + p.Length <= r.data.size()) f(r.data.data() + p.Offset, p.Length);
        }
        return true;
    }
    void close() {
        if (!h) return;
        const DWORD keep = GetLastError();
        Api& a = api();
        if (alt) a.UsbK_AbortPipe(h, alt->endpoint);
        for (auto& r : reads) if (r->pending) { UINT n; a.UsbK_GetOverlappedResult(h, &r->ov, &n, TRUE); r->pending = false; }
        reads.clear();
        if (claimed >= 0) { a.UsbK_SetAltInterface(h, (UCHAR)claimed, FALSE, 0); a.UsbK_ReleaseInterface(h, (UCHAR)claimed, FALSE); claimed = -1; }
        a.UsbK_Free(h);
        h = NULL; alt = NULL;
        SetLastError(keep);
    }
};
}
