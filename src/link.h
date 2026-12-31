// Background camera reader: Windows Media Foundation, or the libusbK driver (usbk.h).
// Posts WM_FRAME, WM_LINK (LinkState) and WM_RANGE (RangeNews) to the window; wParam is the link id. Fetch the picture with take().
#pragma once
#include <windows.h>
#include <cfgmgr32.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <mfreadwrite.h>
#include <strmif.h>
#include <atomic>
#include <memory>
#include <thread>
#include <mutex>
#include <string>
#include <vector>
#include "enhance.h"
#include "thermal.h"
#include "usbk.h"

#define APP_VERSION "1.6"

enum { WM_FRAME = WM_APP + 1, WM_LINK, WM_RANGE };
enum RangeNews { RANGE_SWITCHING, RANGE_HIGH, RANGE_LOW, RANGE_FAILED }; // lParam of WM_RANGE
enum LinkState { LINK_OFF, LINK_OPENING, LINK_NOT_FOUND, LINK_BUSY, LINK_BLOCKED, LINK_UNSUPPORTED, LINK_NO_DLL, LINK_WAITING, LINK_UNREADABLE, LINK_OK };

static const wchar_t AUTO_PORT[] = L"AUTO";  // name used in the settings file for "find the thermal camera"
static const wchar_t USBK_PORT[] = L"LIBUSBK"; // the thermal camera on the libusbK driver
static const wchar_t FILE_PORT[] = L"FILE:"; // recorded raw frames, for tests: FILE:widthxheight:path

template <class T> struct Com { // releases a COM pointer
    T* p = NULL;
    Com() {}
    Com(const Com& o) : p(o.p) { if (p) p->AddRef(); }
    Com& operator=(const Com& o) { if (o.p) o.p->AddRef(); reset(); p = o.p; return *this; }
    ~Com() { reset(); }
    void reset() { if (p) p->Release(); p = NULL; }
    T* operator->() const { return p; }
    T** out() { reset(); return &p; }
    explicit operator bool() const { return p != NULL; }
};

struct Camera { std::wstring id, name; bool known; Com<IMFActivate> act; };

// Cameras Windows knows about. Thermal cameras first, so other webcams are not touched when one is plugged in.
inline std::vector<Camera> listCameras() {
    static const wchar_t* const ids[] = {L"vid_0bda&pid_5830", L"vid_0bda&pid_5840", L"vid_3474", L"vid_1514&pid_0001"};
    std::vector<Camera> first, rest;
    Com<IMFAttributes> a;
    IMFActivate** list = NULL;
    UINT32 n = 0;
    if (FAILED(MFCreateAttributes(a.out(), 1))) return first;
    a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (FAILED(MFEnumDeviceSources(a.p, &list, &n))) return first;
    for (UINT32 i = 0; i < n; i++) {
        Camera c;
        c.act.p = list[i];
        auto text = [&](REFGUID k) {
            WCHAR* s = NULL; UINT32 l = 0;
            std::wstring r;
            if (SUCCEEDED(c.act->GetAllocatedString(k, &s, &l))) { r = s; CoTaskMemFree(s); }
            return r;
        };
        c.id = text(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK);
        c.name = text(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME);
        std::wstring low = c.id;
        if (!low.empty()) CharLowerBuffW(&low[0], (DWORD)low.size());
        c.known = false;
        for (auto k : ids) c.known |= low.find(k) != low.npos;
        (c.known ? first : rest).push_back(c);
    }
    CoTaskMemFree(list);
    first.insert(first.end(), rest.begin(), rest.end());
    return first;
}

// USB devices that may be thermal cameras, and the Windows driver each one uses
struct UsbDevice { std::wstring id, service; };
inline std::vector<UsbDevice> usbDevices() {
    std::vector<UsbDevice> out;
    ULONG len = 0;
    const ULONG flags = CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT;
    if (CM_Get_Device_ID_List_SizeW(&len, L"USB", flags) != CR_SUCCESS || len < 2) return out;
    std::vector<wchar_t> b(len + 1);
    if (CM_Get_Device_ID_ListW(L"USB", b.data(), len, flags) != CR_SUCCESS) return out;
    for (const wchar_t* p = b.data(); *p; p += wcslen(p) + 1) {
        std::wstring s(p);
        CharLowerBuffW(&s[0], (DWORD)s.size());
        if (s.find(L"vid_0bda&pid_58") == s.npos && s.find(L"vid_3474") == s.npos && s.find(L"vid_1514") == s.npos) continue;
        UsbDevice d = {s, L""};
        DEVINST inst;
        wchar_t v[128] = L"";
        ULONG n = sizeof v;
        if (CM_Locate_DevNodeW(&inst, (DEVINSTID_W)p, 0) == CR_SUCCESS &&
            CM_Get_DevNode_Registry_PropertyW(inst, CM_DRP_SERVICE, NULL, v, &n, 0) == CR_SUCCESS) d.service = v;
        out.push_back(d);
    }
    return out;
}

// Written next to the program when switched on in the Help menu.
static std::atomic<bool> cameraLogOn{false};
static std::atomic<int> enhanceLevel{1}; // 0 off, 1 normal, 2 strong
struct Picture { thermal::Frame raw, better; }; // as measured, and enhanced for the eye
static std::atomic<bool> autoCalibrate{true};
enum { RANGE_550, RANGE_120, RANGE_AUTO };
static std::atomic<int> cameraRange{RANGE_120};
inline void writeCameraLog(const std::string& text) {
    std::vector<wchar_t> p(32768);
    GetModuleFileNameW(NULL, p.data(), (DWORD)p.size());
    std::wstring f = p.data();
    f = f.substr(0, f.find_last_of(L'\\') + 1) + L"camera-log.txt";
    HANDLE h = CreateFileW(f.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD n;
    WriteFile(h, text.data(), (DWORD)text.size(), &n, NULL);
    CloseHandle(h);
}
inline std::string utf8(const std::wstring& w) {
    std::string s(w.size() * 3 + 1, 0);
    s.resize(WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], (int)s.size(), NULL, NULL));
    return s;
}

class Link {
    struct State {
        HWND wnd; WPARAM id; std::wstring port; HANDLE stop;
        std::atomic<bool> calibrate{false}, canCalibrate{false}, canRange{false};
        std::mutex m;
        std::unique_ptr<Picture> frame; // newest picture the window has not fetched yet
        std::string log, written;
        LinkState shown = LINK_OPENING;
        ~State() { CloseHandle(stop); }
        bool stopped(DWORD ms) { return WaitForSingleObject(stop, ms) == WAIT_OBJECT_0; }
        void report(LinkState l) { if (l != shown) PostMessageW(wnd, WM_LINK, id, shown = l); }
        void note(const char* f, ...) {
            std::vector<char> b(32768);
            va_list a;
            va_start(a, f);
            vsnprintf(b.data(), b.size(), f, a);
            va_end(a);
            log += b.data(); log += "\r\n";
        }
        void saveLog() {
            if (cameraLogOn && log != written) writeCameraLog(written = log);
        }
    };
    std::shared_ptr<State> st;
    HANDLE thread = NULL;
    WPARAM nextId = 0;

    // Keeps the measuring range (sensor gain) of a P2 Pro at the chosen setting. Works beside the thread that reads the pictures.
    class Range {
        State& s; usbk::Device& cam;
        HANDLE end = CreateEventW(NULL, TRUE, FALSE, NULL);
        std::atomic<int> now{-1};   // 0 low, 1 high, -1 not known yet
        std::atomic<int> pick{-1};  // what the automatic wants
        std::atomic<bool> seen{false};
        DWORD since = 0;            // the picture asks for the other setting since then
        std::thread t;

        void tell(RangeNews n) { PostMessageW(s.wnd, WM_RANGE, s.id, n); }
        bool wait(DWORD ms) { return WaitForSingleObject(end, ms) == WAIT_OBJECT_0; }
        void run() {
            while (!seen) if (wait(50)) return; // the pictures come first
            s.canRange = true;
            while (cameraRange == RANGE_120) if (wait(100)) return; // what the camera starts with: leave it alone
            for (int i = 0; now < 0; i++) {
                const int v = cam.getProperty(usbk::Device::GAIN, end);
                if (v == 0 || v == 1) now = v;
                else if (i == 2 || wait(1000)) { add("Range can't be read, answer %d, error %lu", v, (unsigned long)GetLastError()); if (i == 2) { tell(RANGE_FAILED); s.canRange = false; } return; }
            }
            add("Range: %s gain", now ? "high" : "low");
            int refused = -1;
            do {
                const int mode = cameraRange, want = mode == RANGE_AUTO ? pick < 0 ? (int)now : (int)pick : mode == RANGE_120;
                if (want == now) { refused = -1; continue; }
                if (refused == mode) continue; // until another setting is chosen
                tell(RANGE_SWITCHING);
                const DWORD t0 = GetTickCount();
                busy = true;
                bool ok = cam.setProperty(usbk::Device::GAIN, want, end);
                DWORD e = ok ? 0 : GetLastError();
                if (!ok) busy = false; // nothing changed; give the camera a moment
                if (wait(ok ? 0 : 2000)) return;
                const int v = cam.getProperty(usbk::Device::GAIN, end);
                if (v == 0 || v == 1) now = v;
                ok = now == want;
                if (ok) wait(400); // the first pictures may still be in between
                busy = false;
                pick = -1;
                add("Range to %s gain: %s after %lu ms, error %lu", want ? "high" : "low", ok ? "done" : "refused",
                    (unsigned long)(GetTickCount() - t0), (unsigned long)e);
                tell(!ok ? RANGE_FAILED : want ? RANGE_HIGH : RANGE_LOW);
                refused = ok ? -1 : mode;
                if (mode == RANGE_AUTO && wait(5000)) return; // no hurried switching back and forth
            } while (!wait(100));
        }
        void add(const char* f, ...) { // the log itself belongs to the reading thread
            char b[200];
            va_list a;
            va_start(a, f);
            vsnprintf(b, sizeof b, f, a);
            va_end(a);
            std::lock_guard<std::mutex> l(m);
            notes.push_back(b);
        }
        std::mutex m;
        std::vector<std::string> notes;
    public:
        std::atomic<bool> busy{false};
        Range(State& st, usbk::Device& c) : s(st), cam(c) { t = std::thread([this] { run(); }); }
        ~Range() { SetEvent(end); t.join(); CloseHandle(end); s.canRange = false; }
        Range(const Range&) = delete;
        // Looks at every picture. Hot parts above the high range ask for low; high returns when all is cool again.
        void see(const thermal::Frame& f) {
            seen = true;
            {
                std::lock_guard<std::mutex> l(m);
                for (auto& n : notes) s.note("%s", n.c_str());
                if (!notes.empty()) { notes.clear(); s.saveLog(); }
            }
            if (busy || now < 0) { since = 0; return; }
            const float limit = now ? 120.f : 100.f;
            int hot = 0;
            for (float v : f.t) hot += v > limit;
            const bool other = now ? hot >= 6 : hot < 3;
            if (!other) { since = 0; pick = (int)now; return; }
            const DWORD t = GetTickCount();
            if (!since) since = t | 1;
            if (t - since > (now ? 500u : 3000u)) pick = !now;
        }
    };

    // Decodes frames and hands them to the window
    struct Sink {
        State& s; thermal::Format f; thermal::TSeries ts; enhance::Enhancer enhancer;
        DWORD last = GetTickCount(), lastData = last;
        const DWORD opened = last;
        bool logged = false;
        Range* range = NULL;
        Sink(State& st, thermal::Format fm) : s(st), f(fm) {}
        bool frame(const BYTE* p, size_t n) {
            lastData = GetTickCount();
            auto o = std::make_unique<Picture>();
            const bool ok = thermal::decode(f, p, n, o->raw, ts);
            if (!logged && (ok || lastData - last > 3000)) { logged = true; describe(p, n, ok ? &o->raw : NULL); }
            if (!ok) return false;
            last = lastData;
            if (range) { range->see(o->raw); if (range->busy) { s.report(LINK_OK); return true; } } // half switched pictures show wrong temperatures
            o->better = enhancer.run(o->raw, enhanceLevel); // here and not in the window, which stays quick to respond
            s.report(LINK_OK);
            std::lock_guard<std::mutex> l(s.m);
            const bool post = !s.frame;
            s.frame = std::move(o);
            if (post) PostMessageW(s.wnd, WM_FRAME, s.id, 0);
            return true;
        }
        void describe(const BYTE* p, size_t n, const thermal::Frame* o) {
            s.note("Frame: %u bytes, %s", (unsigned)n, o ? "readable" : "NOT readable");
            if (o) {
                float lo = 1e9f, hi = -1e9f;
                for (float t : o->t) { lo = min(lo, t); hi = max(hi, t); }
                s.note("Temperatures: %.1f to %.1f C", lo, hi);
            }
            auto dump = [&](const char* name, size_t row, size_t rows) {
                const size_t w = f.w * 2;
                std::string t;
                for (size_t i = row * w; i + 1 < min(n, (row + rows) * w); i += 2) {
                    char b[8];
                    snprintf(b, sizeof b, "%04X ", p[i] | p[i + 1] << 8);
                    t += b;
                }
                s.log += name + (": " + t) + "\r\n";
            };
            dump("First row", 0, 1);
            dump(f.kind == thermal::T_SERIES ? "Calibration rows" : "First temperature row",
                 f.kind == thermal::T_SERIES ? f.h : f.firstRow, f.kind == thermal::T_SERIES ? 4 : 1);
            s.saveLog();
        }
        // False when the camera went silent and should be opened again
        bool tick() {
            const DWORD t = GetTickCount();
            if (range && range->busy) last = lastData = t; // the camera may pause
            if (t - last > 3000) s.report(t - lastData < 1500 ? LINK_UNREADABLE : LINK_WAITING);
            return t - lastData < 10000;
        }
    };

    // Receives samples from Media Foundation on its own threads
    struct Callback : IMFSourceReaderCallback {
        std::atomic<ULONG> refs{1};
        HANDLE ready = CreateEventW(NULL, FALSE, FALSE, NULL);
        std::mutex m;
        HRESULT hr = S_OK;
        DWORD flags = 0;
        Com<IMFSample> sample;
        virtual ~Callback() { CloseHandle(ready); }
        STDMETHODIMP QueryInterface(REFIID i, void** o) override {
            if (i != IID_IUnknown && i != __uuidof(IMFSourceReaderCallback)) { *o = NULL; return E_NOINTERFACE; }
            AddRef();
            *o = static_cast<IMFSourceReaderCallback*>(this);
            return S_OK;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return ++refs; }
        STDMETHODIMP_(ULONG) Release() override { const ULONG n = --refs; if (!n) delete this; return n; }
        STDMETHODIMP OnReadSample(HRESULT h, DWORD, DWORD f, LONGLONG, IMFSample* s) override {
            std::lock_guard<std::mutex> l(m);
            hr = h; flags = f;
            sample.reset();
            if (s) { s->AddRef(); sample.p = s; }
            SetEvent(ready);
            return S_OK;
        }
        STDMETHODIMP OnFlush(DWORD) override { return S_OK; }
        STDMETHODIMP OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }
    };

    static LinkState errorState(HRESULT h) {
        if (h == E_ACCESSDENIED) return LINK_BLOCKED; // Windows privacy settings
        if (h == (HRESULT)0xC00D3704 || h == (HRESULT)0xC00D3EA3 || h == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) ||
            h == HRESULT_FROM_WIN32(ERROR_BUSY) || h == HRESULT_FROM_WIN32(ERROR_NO_SYSTEM_RESOURCES)) return LINK_BUSY;
        return LINK_NOT_FOUND;
    }

    struct Opened {
        Com<IMFMediaSource> src;
        Com<IMFSourceReader> reader;
        thermal::Format f;
        ~Opened() { reader.reset(); if (src) src->Shutdown(); }
    };

    static LinkState openCamera(State& s, const Camera& c, Callback* cb, Opened& o) {
        s.note("Camera: %s", utf8(c.name).c_str());
        s.note("  %s", utf8(c.id).c_str());
        HRESULT h = c.act->ActivateObject(__uuidof(IMFMediaSource), (void**)o.src.out());
        Com<IMFAttributes> a;
        if (SUCCEEDED(h)) h = MFCreateAttributes(a.out(), 2);
        if (SUCCEEDED(h)) {
            a->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, cb);
            a->SetUINT32(MF_READWRITE_DISABLE_CONVERTERS, TRUE); // the numbers must arrive untouched
            h = MFCreateSourceReaderFromMediaSource(o.src.p, a.p, o.reader.out());
        }
        if (FAILED(h)) { s.note("  can't be opened, error %08lX", (unsigned long)h); return errorState(h); }
        const DWORD video = (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM;
        Com<IMFMediaType> best;
        for (DWORD i = 0;; i++) {
            Com<IMFMediaType> t;
            if (FAILED(o.reader->GetNativeMediaType(video, i, t.out()))) break;
            GUID sub = {};
            UINT32 w = 0, hh = 0, num = 0, den = 0;
            t->GetGUID(MF_MT_SUBTYPE, &sub);
            MFGetAttributeSize(t.p, MF_MT_FRAME_SIZE, &w, &hh);
            MFGetAttributeRatio(t.p, MF_MT_FRAME_RATE, &num, &den);
            char fcc[12];
            if (isprint(sub.Data1 & 255)) snprintf(fcc, sizeof fcc, "%.4s", (const char*)&sub.Data1);
            else snprintf(fcc, sizeof fcc, "%08lX", (unsigned long)sub.Data1);
            const bool twoBytes = sub == MFVideoFormat_YUY2 || sub == MFVideoFormat_UYVY || sub == MFVideoFormat_YVYU ||
                                  sub.Data1 == MAKEFOURCC('Y', '1', '6', ' ') || sub.Data1 == 81; // 81: 16-bit gray
            const thermal::Format f = twoBytes ? thermal::detect(w, hh) : thermal::Format();
            s.note("  %ux%u %s %.1f fps%s", w, hh, fcc, den ? (double)num / den : 0.0, f.kind ? "  <- temperatures" : "");
            if (f.kind && !best) { best = t; o.f = f; }
        }
        if (!best) return LINK_UNSUPPORTED;
        h = o.reader->SetCurrentMediaType(video, NULL, best.p);
        if (SUCCEEDED(h)) h = o.reader->SetStreamSelection(video, TRUE);
        if (FAILED(h)) { s.note("  format refused, error %08lX", (unsigned long)h); return errorState(h); }
        return LINK_OK;
    }

    static LinkState runCamera(State& s) {
        s.log.clear();
        s.note("Infiray Viewer " APP_VERSION);
        const bool any = s.port == AUTO_PORT;
        LinkState bad = LINK_NOT_FOUND;
        if (any || s.port == USBK_PORT) {
            const LinkState r = runUsbk(s);
            if (r != LINK_NOT_FOUND || s.stopped(0)) return r;
        }
        Com<Callback> cb;
        cb.p = new Callback;
        Opened o;
        bool found = false;
        for (auto& c : listCameras()) {
            if (s.stopped(0)) return LINK_OFF;
            if (!any && c.id != s.port) continue;
            Opened t;
            const LinkState r = openCamera(s, c, cb.p, t);
            if (r == LINK_OK) { std::swap(o.src.p, t.src.p); std::swap(o.reader.p, t.reader.p); o.f = t.f; found = true; break; }
            if (!any || c.known || r == LINK_BLOCKED) bad = r;
        }
        if (!found) {
            for (auto& d : usbDevices()) {
                s.note("USB device: %s, driver %s", utf8(d.id).c_str(), utf8(d.service).c_str());
                if (!any || bad != LINK_NOT_FOUND) continue;
                if (d.id.find(L"vid_3474&pid_45") != d.id.npos) bad = LINK_UNSUPPORTED; // P3 and P1 have their own protocol
                else if (!usbk::api().ok && !lstrcmpiW(d.service.c_str(), L"libusbK")) bad = LINK_NO_DLL;
            }
            if (!usbk::api().ok) s.note("libusbK.dll not found");
            s.note("No thermal camera opened");
            s.saveLog();
            return bad;
        }
        s.saveLog();
        const LinkState r = stream(s, o, cb.p);
        s.canCalibrate = false;
        return r;
    }

    // LINK_NOT_FOUND also when the camera was unplugged; the caller then looks for it again
    static LinkState runUsbk(State& s) {
        usbk::List list;
        if (list.cams.empty()) return LINK_NOT_FOUND;
        KLST_DEVINFO_HANDLE d = list.cams[0];
        s.note("Camera on the libusbK driver: %s, %s", d->DeviceDesc, d->DeviceID);
        usbk::Device cam;
        auto failed = [&] {
            const DWORD e = GetLastError();
            s.note("  %s failed, error %lu", cam.step, (unsigned long)e);
            s.saveLog();
            return e == ERROR_ACCESS_DENIED || e == ERROR_BUSY || e == ERROR_SHARING_VIOLATION || e == ERROR_RESOURCE_NOT_AVAILABLE ? LINK_BUSY : LINK_WAITING;
        };
        if (!cam.open(d)) return failed();
        s.note("Descriptor: %s", hex(cam.descriptor.data(), cam.descriptor.size()).c_str());
        const uvc::Camera& c = cam.cam;
        for (auto& z : c.sizes)
            s.note("  %dx%d %s %.1f fps%s", z.w, z.h, z.twoBytes ? "16-bit" : "other", z.interval ? 1e7 / z.interval : 0.0,
                   &z - c.sizes.data() == c.best ? "  <- temperatures" : "");
        if (c.best < 0 || c.stream < 0) { s.note("No picture size with temperatures"); s.saveLog(); return LINK_UNSUPPORTED; }
        std::string answer;
        const bool ok = cam.start(answer);
        const DWORD e = GetLastError();
        s.note("Video version %x, answer %s", c.version, answer.c_str());
        SetLastError(e);
        if (!ok) return failed();
        s.note("Streaming: setting %d, endpoint %02X, %s, %d bytes, payload %u", cam.alt->number, cam.alt->endpoint,
               cam.alt->iso ? "isochronous" : "bulk", cam.alt->bytes, (unsigned)cam.payload);
        s.saveLog();

        Sink sink(s, c.format);
        std::unique_ptr<Range> range;
        if (c.format.kind == thermal::P_SERIES) { range = std::make_unique<Range>(s, cam); sink.range = range.get(); }
        uvc::Joiner join((size_t)c.format.w * c.format.streamH * 2);
        int payloads = 0, badPackets = 0, failures = 0, frames = 0;
        std::string sample;
        bool told = false;
        auto summary = [&](const char* when) {
            s.note("%s: %d payloads, %d frames, %d broken frames, %d bad packets", when, payloads, frames, join.broken, badPackets);
            s.note("First payloads: %s", sample.c_str());
            s.saveLog();
        };
        auto tick = [&] {
            if (!told && GetTickCount() - sink.opened > 3000) { told = true; summary("After 3 s"); }
            return sink.tick();
        };
        for (size_t i = 0;; i = (i + 1) % cam.reads.size()) { // reads finish in the order they were started
            usbk::Read& r = *cam.reads[i];
            HANDLE w[2] = {s.stop, r.ov.hEvent};
            DWORD k;
            while ((k = WaitForMultipleObjects(2, w, FALSE, 200)) == WAIT_TIMEOUT)
                if (!tick()) break;
            if (k == WAIT_OBJECT_0) return LINK_OFF;
            if (k != WAIT_OBJECT_0 + 1) break;
            const bool good = cam.finish(r, [&](const BYTE* p, size_t n) {
                if (!p) { join.lost(); return; }
                if (payloads++ < 12) sample += hex(p, min(n, (size_t)16)) + "(" + std::to_string(n) + ") ";
                join.push(p, n, [&](const BYTE* f, size_t m) { frames++; sink.frame(f, m); });
            }, badPackets);
            const DWORD err = GetLastError();
            if (!good) join.lost();
            failures = good ? 0 : failures + 1;
            if (failures > 40 || !cam.submit(r)) {
                s.note("Stream ended, error %lu", (unsigned long)(good ? GetLastError() : err));
                s.saveLog();
                return LINK_NOT_FOUND;
            }
            if (!tick()) break;
        }
        summary("No pictures");
        return LINK_WAITING;
    }
    static std::string hex(const BYTE* p, size_t n) {
        std::string t;
        char b[4];
        for (size_t i = 0; i < n; i++) { snprintf(b, sizeof b, "%02X ", p[i]); t += b; }
        return t;
    }

    static LinkState stream(State& s, Opened& o, Callback* cb) {
        const DWORD video = (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM;
        const bool t = o.f.kind == thermal::T_SERIES;
        // The T series takes its commands through the webcam zoom control
        Com<IAMCameraControl> ctl;
        if (t) o.src->QueryInterface(__uuidof(IAMCameraControl), (void**)ctl.out());
        auto send = [&](long v) {
            const HRESULT h = ctl ? ctl->Set(CameraControl_Zoom, v, CameraControl_Flags_Manual) : E_NOINTERFACE;
            if (FAILED(h)) s.note("Command %04lX failed, error %08lX", v, (unsigned long)h);
        };
        enum : long { RAW_MODE = 0x8004, SHUTTER = 0x8000 };
        const DWORD CAL_EVERY = 180000;
        if (t) send(RAW_MODE);
        s.canCalibrate = t && ctl;
        s.calibrate = t; // once at the start
        Sink sink(s, o.f);
        HRESULT h = o.reader->ReadSample(video, 0, NULL, NULL, NULL, NULL);
        DWORD lastMode = GetTickCount(), lastCal = lastMode;
        HANDLE w[2] = {s.stop, cb->ready};
        LinkState result = LINK_NOT_FOUND;
        while (SUCCEEDED(h)) {
            const DWORD r = WaitForMultipleObjects(2, w, FALSE, 200);
            if (r == WAIT_OBJECT_0) break;
            if (r == WAIT_OBJECT_0 + 1) {
                Com<IMFSample> smp;
                DWORD flags;
                {
                    std::lock_guard<std::mutex> l(cb->m);
                    std::swap(smp.p, cb->sample.p);
                    h = cb->hr; flags = cb->flags;
                }
                if (FAILED(h) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) break;
                bool ok = true;
                Com<IMFMediaBuffer> buf;
                if (smp && SUCCEEDED(smp->ConvertToContiguousBuffer(buf.out()))) {
                    BYTE* p; DWORD n;
                    if (SUCCEEDED(buf->Lock(&p, NULL, &n))) { ok = sink.frame(p, n); buf->Unlock(); }
                }
                const DWORD now = GetTickCount();
                if (t && !ok && now - lastMode > 500) { lastMode = now; send(RAW_MODE); }
                if (t && ok && (s.calibrate.exchange(false) || (autoCalibrate && now - lastCal > CAL_EVERY))) { lastCal = now; send(SHUTTER); }
                smp.reset(); buf.reset();
                h = o.reader->ReadSample(video, 0, NULL, NULL, NULL, NULL);
            }
            if (!sink.tick()) break;
        }
        if (FAILED(h)) {
            result = errorState(h);
            s.note("Stream ended, error %08lX", (unsigned long)h);
        }
        s.saveLog();
        return result;
    }

    static LinkState runFile(State& s) {
        int w = 0, h = 0, at = 0;
        const wchar_t* p = s.port.c_str() + wcslen(FILE_PORT);
        if (swscanf(p, L"%dx%d:%n", &w, &h, &at) != 2 || !at) return LINK_NOT_FOUND;
        const thermal::Format f = thermal::detect(w, h);
        if (!f.kind) return LINK_UNSUPPORTED;
        HANDLE file = CreateFileW(p + at, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (file == INVALID_HANDLE_VALUE) return LINK_NOT_FOUND;
        Sink sink(s, f);
        std::vector<BYTE> b((size_t)w * h * 2);
        bool any = false;
        while (!s.stopped(any ? 40 : 0)) {
            DWORD n = 0;
            if (!ReadFile(file, b.data(), (DWORD)b.size(), &n, NULL)) break;
            if (n < b.size()) { if (!any) break; any = false; SetFilePointer(file, 0, NULL, FILE_BEGIN); continue; }
            any = true;
            sink.frame(b.data(), n);
            sink.tick();
        }
        CloseHandle(file);
        return LINK_NOT_FOUND;
    }

    static DWORD WINAPI main(LPVOID arg) {
        std::unique_ptr<std::shared_ptr<State>> own((std::shared_ptr<State>*)arg);
        State& s = **own;
        CoInitializeEx(NULL, COINIT_MULTITHREADED);
        while (!s.stopped(0)) {
            const LinkState e = s.port.compare(0, wcslen(FILE_PORT), FILE_PORT) ? runCamera(s) : runFile(s);
            if (s.stopped(0)) break;
            s.report(e);
            if (s.stopped(1000)) break; // then try again
        }
        CoUninitialize();
        return 0;
    }

public:
    WPARAM id() const { return st ? st->id : 0; }
    std::wstring port() const { return st ? st->port : L""; }
    bool canCalibrate() const { return st && st->canCalibrate; }
    bool canRange() const { return st && st->canRange; }
    void calibrate() { if (st) st->calibrate = true; }
    std::unique_ptr<Picture> take() {
        if (!st) return NULL;
        std::lock_guard<std::mutex> l(st->m);
        return std::move(st->frame);
    }
    // Waits a moment so the camera is free again for this or another program
    void close() {
        if (st) SetEvent(st->stop);
        if (thread) { WaitForSingleObject(thread, 1500); CloseHandle(thread); thread = NULL; }
        st.reset();
    }
    void open(HWND wnd, const std::wstring& port) {
        close();
        st = std::make_shared<State>();
        st->wnd = wnd; st->id = ++nextId; st->port = port;
        st->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
        auto* arg = new std::shared_ptr<State>(st);
        thread = CreateThread(NULL, 0, main, arg, 0, NULL);
        if (!thread) delete arg;
    }
};
