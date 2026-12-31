// A stand-in for libusbK.dll with a simulated P2 Pro, for running the viewer in Wine. It checks how it is used:
// mistakes and the clean end go to usbk-check.txt next to the program.
// Frames come from the raw file in FAKECAM_FILE. FAKEUSB_MODE: iso, bulk, noisy, busy, silent, unplug (after 3 s), none.
#define KUSB_EXPORTS
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <deque>
#include <mutex>
#include <string>
#include <vector>
#include <algorithm>
using std::min; using std::max;
#include "../src/usbk.h"
#define X extern "C" __declspec(dllexport)
static std::string env(const char* n) { char b[512] = ""; GetEnvironmentVariableA(n, b, 512); return b; }
static void say(const char* f, ...) {
    FILE* o = fopen("usbk-check.txt", "a"); va_list a; va_start(a, f); vfprintf(o, f, a); va_end(a); fputc('\n', o); fclose(o);
}
static const DWORD FRAME = 256 * 384 * 2;
static std::string mode;
static std::vector<BYTE> desc;
static const int ALTS[] = {192, 384, 512, 640, 800, 944, 1280, 1984, 3060};
static void build() {
    mode = env("FAKEUSB_MODE"); desc.clear();
    auto add = [](std::initializer_list<int> v) { desc.push_back((BYTE)(v.size() + 1)); for (int x : v) desc.push_back((BYTE)x); };
    add({2, 0, 0, 2, 1, 0, 0x80, 250});
    add({11, 0, 2, 14, 3, 0, 5});
    add({4, 0, 0, 1, 14, 1, 0, 5});
    add({0x24, 1, 0, 1, 13, 0, 0, 0x6C, 0xDC, 2, 1, 1});
    add({5, 0x83, 3, 16, 0, 6});
    const bool bulk = mode == "bulk";
    add({4, 1, 0, bulk ? 1 : 0, 14, 2, 0, 0});
    add({0x24, 1, 1, 0, 0, 0x81, 0, 3, 0, 0, 0, 1, 0});
    add({0x24, 4, 1, 2, 'Y','U','Y','2', 0,0,0x10,0, 0x80,0,0,0xAA, 0,0x38,0x9B,0x71, 16, 1, 0, 0, 0, 0});
    for (int k = 1; k <= 2; k++) { const int h = 192 * k; add({0x24, 5, k, 0, 0, 1, h & 255, h >> 8, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0x80,0x1A,6,0, 1, 0x80,0x1A,6,0}); }
    if (bulk) add({5, 0x81, 2, 0, 2, 0});
    else for (int i = 0; i < 9; i++) {
        const int b = ALTS[i], m = b <= 1024 ? 1 : b <= 2048 ? 2 : 3, w = b / m | (m - 1) << 11;
        add({4, 1, i + 1, 1, 14, 2, 0, 0}); add({5, 0x81, 5, w & 255, w >> 8, 1});
    }
    desc[2] = (BYTE)desc.size(); desc[3] = (BYTE)(desc.size() >> 8);
}
struct Job { BYTE* p; UINT n; OVERLAPPED* ov; KISO_CONTEXT* c; };
static std::mutex m;
static std::deque<Job> jobs;
static HANDLE quit, thread;
static bool opened = false, claimed = false, committed = false, gone = false, ending = false;
static int alt = 0;
static BYTE probe[26];
static KLST_DEVINFO dev;

static void done(Job& j, DWORD status, UINT n) { j.ov->InternalHigh = n; j.ov->Internal = status; SetEvent(j.ov->hEvent); }
static DWORD WINAPI stream(LPVOID) {
    HANDLE f = CreateFileA(env("FAKECAM_FILE").c_str(), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    std::vector<BYTE> fr(FRAME);
    DWORD pos = FRAME; int fid = 0, count = 0, starved = 0;
    const DWORD t0 = GetTickCount();
    double clock = 0; // ms the simulated bus has run
    auto payload = [&](BYTE* o, DWORD room) { // one packet of the camera at the time "clock"
        if (pos == FRAME) {
            if (clock < count * 40.0) { o[0] = 12; o[1] = (BYTE)(0x80 | fid); return (DWORD)12; } // nothing to send yet: header only
            DWORD n; ReadFile(f, fr.data(), FRAME, &n, 0);
            if (n < FRAME) { SetFilePointer(f, 0, 0, FILE_BEGIN); ReadFile(f, fr.data(), FRAME, &n, 0); }
            pos = 0; fid ^= 1; count++;
        }
        const DWORD k = min(room - 12, FRAME - pos);
        memset(o, 0, 12); o[0] = 12; o[1] = (BYTE)(0x80 | fid);
        memcpy(o + 12, &fr[pos], k); pos += k;
        if (pos == FRAME) o[1] |= 2;
        return k + 12;
    };
    while (WaitForSingleObject(quit, 0) == WAIT_TIMEOUT) {
        if (clock > GetTickCount() - t0 || mode == "silent") { Sleep(1); continue; }
        Job j;
        {
            std::lock_guard<std::mutex> l(m);
            if (mode == "unplug" && !gone && GetTickCount() - t0 > 3000) { gone = true; for (auto& x : jobs) done(x, 0xC000009D, 0); jobs.clear(); }
            if (jobs.empty()) { if (++starved == 1 && !gone && !ending) say("MISTAKE: no read was waiting"); Sleep(1); continue; }
            j = jobs.front(); jobs.pop_front();
        }
        if (j.c) {
            const int b = ALTS[alt - 1];
            for (int i = 0; i < j.c->NumberOfPackets; i++, clock += 0.125) {
                KISO_PACKET& p = j.c->IsoPackets[i];
                p.Length = (USHORT)payload(j.p + p.Offset, b); p.Status = 0;
                if (mode == "noisy" && rand() % 2000 == 0) { p.Length = 0; p.Status = 11; }
            }
            done(j, 0, j.n);
        } else {
            DWORD n = payload(j.p, 16384);
            while (n == 12 && WaitForSingleObject(quit, 0) == WAIT_TIMEOUT) { Sleep(1); clock = GetTickCount() - t0; n = payload(j.p, 16384); }
            clock += 1; done(j, 0, n);
        }
    }
    CloseHandle(f);
    return 0;
}
X BOOL KUSB_API LstK_Init(KLST_HANDLE* l, KLST_FLAG) {
    build(); *l = (KLST_HANDLE)1; dev.Connected = TRUE; dev.Common.Vid = 0x0BDA; dev.Common.Pid = 0x5830;
    strcpy(dev.DeviceDesc, "USB Camera"); strcpy(dev.DeviceID, "USB\\VID_0BDA&PID_5830\\SIMULATED"); return TRUE;
}
X BOOL KUSB_API LstK_Free(KLST_HANDLE) { return TRUE; }
X BOOL KUSB_API LstK_MoveNext(KLST_HANDLE, KLST_DEVINFO_HANDLE* d) {
    if (*d || mode == "none") { *d = NULL; SetLastError(ERROR_NO_MORE_ITEMS); return FALSE; }
    *d = &dev; return TRUE;
}
X BOOL KUSB_API UsbK_Init(KUSB_HANDLE* h, KLST_DEVINFO_HANDLE d) {
    if (mode == "busy") { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    if (opened || d != &dev) say("MISTAKE: opened twice or wrong device");
    opened = true; gone = committed = ending = false; alt = 0; *h = (KUSB_HANDLE)2; return TRUE;
}
static void halt() { if (thread) { SetEvent(quit); WaitForSingleObject(thread, INFINITE); CloseHandle(thread); thread = NULL; } }
X BOOL KUSB_API UsbK_Free(KUSB_HANDLE) {
    halt();
    if (!jobs.empty()) say("MISTAKE: closed with %d waiting reads", (int)jobs.size());
    if (claimed) say("MISTAKE: interface not released");
    if (alt) say("MISTAKE: stream left on");
    opened = false; say("closed"); return TRUE;
}
X BOOL KUSB_API UsbK_ClaimInterface(KUSB_HANDLE, UCHAR n, BOOL x) { if (n != 1 || x) say("MISTAKE: claimed %d", n); claimed = true; return TRUE; }
X BOOL KUSB_API UsbK_ReleaseInterface(KUSB_HANDLE, UCHAR, BOOL) { claimed = false; return TRUE; }
static void go() { if (!thread) { quit = CreateEventW(0, 1, 0, 0); thread = CreateThread(0, 0, stream, 0, 0, 0); } }
X BOOL KUSB_API UsbK_SetAltInterface(KUSB_HANDLE, UCHAR n, BOOL, UCHAR a) {
    if (!claimed || n != 1 || a > 9) say("MISTAKE: setting %d without claim or on interface %d", a, n);
    if (a && !committed) say("MISTAKE: stream started before the format was set");
    if (a && a != 5) say("MISTAKE: setting %d chosen, 5 fits the 800 bytes asked for", a);
    if (!a) halt();
    alt = a; return TRUE;
}
X BOOL KUSB_API UsbK_GetDescriptor(KUSB_HANDLE, UCHAR t, UCHAR, USHORT, PUCHAR b, UINT n, PUINT got) {
    if (t != 2) return FALSE;
    *got = min(n, (UINT)desc.size()); memcpy(b, desc.data(), *got); return TRUE;
}
// The settings mailbox of the P2 Pro. FAKEUSB_GAIN: refuse (error when set), mute (no answers), low (starts there)
static BOOL mailbox(const WINUSB_SETUP_PACKET& s, PUCHAR b, UINT n, PUINT got) {
    static BYTE head[8]; static bool half = false; static int gain = env("FAKEUSB_GAIN") == "low" ? 0 : 1, answer = 0; static DWORD until = 0; static BYTE error = 0;
    const std::string g = env("FAKEUSB_GAIN");
    if (g == "mute") { SetLastError(ERROR_SEM_TIMEOUT); return FALSE; }
    if (s.Value != 0x78 || n != s.Length) say("MISTAKE: mailbox value %04X", s.Value);
    const bool busy = GetTickCount() < until;
    *got = n;
    if (s.RequestType == 0x41 && s.Request == 0x45 && n == 8) {
        if (busy) say("MISTAKE: command while busy");
        if (s.Index == 0x9D00) { memcpy(head, b, 8); half = true; return TRUE; }
        if (s.Index != 0x1D08 || !half) say("MISTAKE: mailbox %04X", s.Index);
        half = false; error = 0;
        const int code = head[0] | head[1] << 8, which = head[2] << 8 | head[3], v = head[4] << 24 | head[5] << 16 | head[6] << 8 | head[7];
        if (which != 5 || (code == 0x8514 ? v != 0 || b[7] != 2 : code != 0xC514 || v > 1 || b[7])) say("MISTAKE: command %04X %d %d", code, which, v);
        if (code == 0x8514) { answer = gain; until = GetTickCount() + 20; }
        else { say("gain set to %d", v); until = GetTickCount() + 1500; if (g == "refuse") error = 0x04; else gain = v; }
        return TRUE;
    }
    if (s.RequestType == 0xC1 && s.Request == 0x44 && s.Index == 0x200 && n == 1) { b[0] = busy ? 1 : 0; if (error) b[0] = error | 1; return TRUE; }
    if (s.RequestType == 0xC1 && s.Request == 0x44 && s.Index == 0x1D10 && n == 2) { if (busy) say("MISTAKE: answer read too early"); b[0] = 0; b[1] = (BYTE)answer; return TRUE; }
    say("MISTAKE: unknown mailbox request %02X %02X %04X", s.RequestType, s.Request, s.Index); return FALSE;
}
X BOOL KUSB_API UsbK_ControlTransfer(KUSB_HANDLE, WINUSB_SETUP_PACKET s, PUCHAR b, UINT n, PUINT got, LPOVERLAPPED) {
    if ((s.RequestType & 0x60) == 0x40) return mailbox(s, b, n, got);
    if (s.Index != 1 || n != 26 || s.Length != n || !claimed) say("MISTAKE: control request index %d length %d", s.Index, n);
    if (s.RequestType == 0x21 && s.Request == 1 && s.Value == 0x100) memcpy(probe, b, 26);
    else if (s.RequestType == 0xA1 && s.Request == 0x81 && s.Value == 0x100) {
        uvc::put32(probe + 18, FRAME); uvc::put32(probe + 22, mode == "bulk" ? 16384 : 800); memcpy(b, probe, 26);
    } else if (s.RequestType == 0x21 && s.Request == 1 && s.Value == 0x200) {
        if (b[2] != 1 || b[3] != 2) say("MISTAKE: format %d size %d chosen", b[2], b[3]);
        committed = true;
    } else { say("MISTAKE: unknown request %02X %02X %04X", s.RequestType, s.Request, s.Value); return FALSE; }
    *got = n; return TRUE;
}
static BOOL queue(UCHAR pipe, Job j) {
    std::lock_guard<std::mutex> l(m);
    if (pipe != 0x81 || !committed) say("MISTAKE: read on pipe %02X", pipe);
    if (gone) { SetLastError(ERROR_GEN_FAILURE); return FALSE; }
    ResetEvent(j.ov->hEvent); j.ov->Internal = STATUS_PENDING; jobs.push_back(j); go();
    SetLastError(ERROR_IO_PENDING); return FALSE;
}
X BOOL KUSB_API UsbK_ReadPipe(KUSB_HANDLE, UCHAR p, PUCHAR b, UINT n, PUINT, LPOVERLAPPED o) {
    if (mode != "bulk" || n % 512 || n < 16384) say("MISTAKE: bulk read of %u", n);
    return queue(p, {b, n, o, NULL});
}
X BOOL KUSB_API UsbK_IsoReadPipe(KUSB_HANDLE, UCHAR p, PUCHAR b, UINT n, LPOVERLAPPED o, PKISO_CONTEXT c) {
    if (!alt) { say("MISTAKE: read without stream"); return FALSE; }
    if (c->NumberOfPackets <= 0 || c->NumberOfPackets % 8 || n != (UINT)c->NumberOfPackets * ALTS[alt - 1]) say("MISTAKE: %d packets, %u bytes", c->NumberOfPackets, n);
    for (int i = 0; i < c->NumberOfPackets; i++) if (c->IsoPackets[i].Offset != (UINT)i * ALTS[alt - 1]) { say("MISTAKE: packet place"); break; }
    return queue(p, {b, n, o, c});
}
X BOOL KUSB_API UsbK_AbortPipe(KUSB_HANDLE, UCHAR) { std::lock_guard<std::mutex> l(m); ending = true; for (auto& j : jobs) done(j, 0xC0000120, 0); jobs.clear(); return TRUE; }
X BOOL KUSB_API UsbK_ResetPipe(KUSB_HANDLE, UCHAR) { return TRUE; }
X BOOL KUSB_API UsbK_SetPipePolicy(KUSB_HANDLE, UCHAR, UINT, UINT, PVOID) { return TRUE; }
X BOOL KUSB_API UsbK_GetOverlappedResult(KUSB_HANDLE, LPOVERLAPPED o, PUINT n, BOOL wait) {
    if (wait) WaitForSingleObject(o->hEvent, INFINITE);
    *n = (UINT)o->InternalHigh;
    if (o->Internal) { SetLastError(o->Internal == 0xC0000120 ? ERROR_OPERATION_ABORTED : ERROR_GEN_FAILURE); return FALSE; }
    return TRUE;
}
