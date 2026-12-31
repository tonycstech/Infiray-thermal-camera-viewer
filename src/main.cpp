// Infiray Viewer: live picture and temperatures of an Infiray USB thermal camera for streaming.
#include <winsock2.h>
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <objidl.h>
#include <algorithm>
using std::min; using std::max;
#include <gdiplus.h>
#include <deque>
#include <map>
#include "link.h"
#include "enhance.h"
#include "tone.h"
#include "web.h"
#include "about.h"
using namespace Gdiplus;

enum { WM_PRESENT = WM_APP + 20 };
enum {
    ID_GRAPH = 100, ID_TOPMOST, ID_CLEAN, ID_CLEARGRAPH, ID_TEXTCOLOR, ID_BACKCOLOR, ID_DARK, ID_GREEN,
    ID_REMPOS, ID_AUTOCON, ID_REMGRAPH, ID_DISCONNECT, ID_EXIT, ID_VERSION, ID_LOG, ID_GRAPHCOLOR,
    ID_READ, ID_HOLD, ID_LOCK, ID_MIRROR, ID_SMOOTH, ID_MARKHOT, ID_MARKSPOT, ID_MARKCOLD, ID_CENTER,
    ID_FAHRENHEIT, ID_CALIBRATE, ID_AUTOCAL, ID_SAVE, ID_BAR,
    ID_SPAN = 200, ID_TRANS = 220, ID_OUTLINE = 240, ID_PALETTE = 250, ID_TURN = 260, ID_SOURCE = 270, ID_ZOOM = 280, ID_ENHANCE = 290, ID_SENSE = 295, ID_RANGE = 85, ID_PORT = 300,
    TIMER_FRAME = 1, TIMER_CLICK, TIMER_TOAST
};
static const int SPANS[] = {5, 10, 30, 60, 300, 900};
enum { NSPANS = 6 };
static const wchar_t* const SPAN_NAMES[] = {L"5 seconds", L"10 seconds", L"30 seconds", L"1 minute", L"5 minutes", L"15 minutes"};
static const int TRANS[] = {0, 25, 50, 75, 100};
static const wchar_t* const TRANS_NAMES[] = {L"0% (solid)", L"25%", L"50%", L"75%", L"100% (no background)"};
static const wchar_t* const OUTLINE_NAMES[] = {L"Off", L"Thin", L"Thick"};
static const wchar_t* const TURN_NAMES[] = {L"0\u00B0", L"90\u00B0", L"180\u00B0", L"270\u00B0"};
static const int ZOOMS[] = {1, 2, 0}; // window pixels per camera pixel; 0 fills whatever size the window has
static const wchar_t* const ZOOM_NAMES[] = {L"Camera size (X&1)", L"Double camera size (X&2)", L"&Free (drag the edges)"};
enum { HOT, SPOT, COLD, NSOURCES };
static const wchar_t* const SOURCE_NAMES[] = {L"Hottest point", L"Spot", L"Coldest point"};
static const wchar_t* const READ_NAMES[] = {L"MAX", L"SPOT", L"MIN"};
static const COLORREF SOURCE_COLORS[] = {RGB(255, 96, 80), RGB(255, 255, 255), RGB(90, 180, 255)};
static const wchar_t APP[] = L"Infiray Viewer";

struct Palette { const wchar_t* name; int n; COLORREF c[17]; }; // evenly spaced colors, cold to hot
static const Palette PALETTES[] = {
    {L"Iron", 7, {RGB(0, 0, 16), RGB(44, 0, 120), RGB(138, 0, 150), RGB(212, 44, 84), RGB(246, 122, 10), RGB(255, 204, 40), RGB(255, 255, 240)}},
    {L"Rainbow", 7, {RGB(10, 0, 70), RGB(0, 50, 220), RGB(0, 180, 220), RGB(30, 200, 60), RGB(240, 230, 20), RGB(250, 110, 0), RGB(220, 0, 20)}},
    {L"Vivid", 17, {RGB(10, 0, 20), RGB(26, 0, 50), RGB(42, 1, 90), RGB(52, 0, 150), RGB(8, 0, 238), RGB(0, 70, 250), RGB(2, 146, 254),
                    RGB(2, 228, 254), RGB(8, 190, 170), RGB(19, 104, 65), RGB(90, 55, 20), RGB(146, 32, 8), RGB(205, 15, 4), RGB(250, 8, 0),
                    RGB(252, 90, 0), RGB(252, 165, 3), RGB(255, 240, 30)}},
    {L"White hot", 2, {RGB(0, 0, 0), RGB(255, 255, 255)}},
    {L"Black hot", 2, {RGB(255, 255, 255), RGB(0, 0, 0)}},
    {L"Red hot", 5, {RGB(0, 0, 0), RGB(110, 110, 110), RGB(215, 215, 215), RGB(255, 120, 40), RGB(230, 0, 0)}},
};
enum { NPALETTES = 6, VIVID = 2 };
static const wchar_t* const SENSE_NAMES[] = {L"&Low  (even color scale)", L"&Medium", L"&High", L"&Very high  (most detail beside hot parts)"};
static const float SENSE_AMOUNT[] = {0, 0.5f, 0.75f, 0.92f};
static const wchar_t* const RANGE_NAMES[] = {L"Up to &550 \u00B0C  (from 20 \u00B0C, more noise)", L"Up to &120 \u00B0C  (from -20 \u00B0C, clearest)", L"&Automatic"};
static const wchar_t* const ENHANCE_NAMES[] = {L"Off", L"Normal", L"Strong"};

// ---------- settings ----------
struct Config {
    std::wstring file, port = AUTO_PORT;
    bool rememberPos = true, autoConnect = true, rememberGraph = true;
    bool graph = true, read = true, topmost = false, clean = false;
    bool mirror = false, smooth = true, fahrenheit = false, bar = true, mark[NSOURCES] = {true, true, false};
    int palette = 0, turns = 0, source = HOT, zoom = 0, enhance = 1, sense = 1, range = RANGE_120;
    double spotX = 0.5, spotY = 0.5; // on the sensor, so it stays on the same part when the picture is turned
    int span = 30, x = 0, y = 0, w = 0, h = 0;
    int camW = 256, camH = 192; // pixels of the last camera, so the window has its shape from the start
    COLORREF text = RGB(120, 255, 180), back = RGB(14, 17, 22), trace = RGB(63, 169, 245);
    int transparency = 50, outline = 1, webPort = 6163;
    bool warned = false;

    int num(const wchar_t* s, const wchar_t* k, int d) { return (int)GetPrivateProfileIntW(s, k, d, file.c_str()); }
    COLORREF color(const wchar_t* k, COLORREF d) {
        wchar_t b[16];
        unsigned r, g, bl;
        GetPrivateProfileStringW(L"Display", k, L"", b, 16, file.c_str());
        return swscanf(b, L"#%2x%2x%2x", &r, &g, &bl) == 3 ? RGB(r, g, bl) : d;
    }
    std::map<std::wstring, std::wstring> written; // only what changed goes to the file
    void put(const wchar_t* s, const wchar_t* k, const std::wstring& v) {
        const auto old = written.find(std::wstring(s) + L'/' + k);
        if (old != written.end() && old->second == v) return;
        written[std::wstring(s) + L'/' + k] = v;
        if (!WritePrivateProfileStringW(s, k, v.c_str(), file.c_str()) && !warned) {
            warned = true;
            MessageBoxW(NULL, (L"Settings can't be saved to\n" + file +
                L"\n\nMove the program to a folder you can write to, such as Documents.").c_str(), APP, MB_ICONWARNING);
        }
    }
    void put(const wchar_t* s, const wchar_t* k, int v) { put(s, k, std::to_wstring(v)); }
    static std::wstring hex(COLORREF c) {
        wchar_t b[16];
        wsprintfW(b, L"#%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c));
        return b;
    }
    void load() {
        std::vector<wchar_t> p(32768);
        GetModuleFileNameW(NULL, p.data(), (DWORD)p.size());
        file = p.data();
        file = file.substr(0, file.find_last_of(L'\\') + 1) + L"Infiray config.ini";
        std::vector<wchar_t> b(1024);
        GetPrivateProfileStringW(L"Connection", L"Camera", AUTO_PORT, b.data(), (DWORD)b.size(), file.c_str());
        port = b.data();
        autoConnect = num(L"Connection", L"AutoConnect", 1);
        rememberPos = num(L"Window", L"RememberPosition", 1);
        if (rememberPos) {
            x = num(L"Window", L"X", 0); y = num(L"Window", L"Y", 0);
            w = num(L"Window", L"Width", 0); h = num(L"Window", L"Height", 0);
        }
        camW = num(L"Picture", L"CameraWidth", 256); camH = num(L"Picture", L"CameraHeight", 192);
        if (camW < 16 || camW > 4096 || camH < 16 || camH > 4096) { camW = 256; camH = 192; }
        topmost = num(L"Window", L"AlwaysOnTop", 0);
        clean = num(L"Window", L"HideFrame", 0);
        palette = max(0, min(NPALETTES - 1, num(L"Picture", L"Colors", VIVID)));
        enhance = max(0, min(2, num(L"Picture", L"Enhance", 1)));
        sense = max(0, min(3, num(L"Picture", L"Sensitivity", 1)));
        range = max(0, min(2, num(L"Picture", L"CameraRange", RANGE_120)));
        turns = num(L"Picture", L"Turn", 0) / 90 & 3;
        mirror = num(L"Picture", L"Mirror", 0);
        smooth = num(L"Picture", L"Smooth", 1);
        bar = num(L"Picture", L"ColorScale", 1);
        zoom = max(0, min(2, num(L"Window", L"VideoScale", 0)));
        mark[HOT] = num(L"Picture", L"MarkHottest", 1);
        mark[SPOT] = num(L"Picture", L"MarkSpot", 1);
        mark[COLD] = num(L"Picture", L"MarkColdest", 0);
        spotX = max(0, min(1000, num(L"Picture", L"SpotX", 500))) / 1000.0;
        spotY = max(0, min(1000, num(L"Picture", L"SpotY", 500))) / 1000.0;
        fahrenheit = num(L"Display", L"Fahrenheit", 0);
        read = num(L"Display", L"Readings", 1);
        rememberGraph = num(L"Graph", L"RememberState", 1);
        if (rememberGraph) graph = num(L"Graph", L"Visible", 1);
        source = max(0, min(NSOURCES - 1, num(L"Graph", L"Source", HOT)));
        span = num(L"Graph", L"TimeSpan", 30);
        if (std::find(std::begin(SPANS), std::end(SPANS), span) == std::end(SPANS)) span = 30;
        text = color(L"TextColor", text);
        back = color(L"BackColor", back);
        trace = color(L"GraphColor", trace);
        transparency = max(0, min(100, num(L"Display", L"Transparency", 50)));
        outline = max(0, min(2, num(L"Display", L"TextOutline", 1)));
        webPort = num(L"OBS", L"Port", 6163);
        autoCalibrate = num(L"Options", L"AutoCalibrate", 1) != 0;
        cameraLogOn = num(L"Log", L"CameraLog", 0) != 0;
    }
    void save() {
        if (port.compare(0, wcslen(FILE_PORT), FILE_PORT)) put(L"Connection", L"Camera", port);
        put(L"Connection", L"AutoConnect", autoConnect);
        put(L"Window", L"RememberPosition", rememberPos);
        if (rememberPos && w > 0) {
            put(L"Window", L"X", x); put(L"Window", L"Y", y);
            put(L"Window", L"Width", w); put(L"Window", L"Height", h);
        }
        put(L"Window", L"AlwaysOnTop", topmost);
        put(L"Window", L"HideFrame", clean);
        put(L"Picture", L"Colors", palette); // was "Palette" up to version 1.3, with other numbers
        put(L"Picture", L"Enhance", enhance);
        put(L"Picture", L"Sensitivity", sense); // 0 low ... 3 very high
        put(L"Picture", L"CameraRange", range); // 0 up to 550 C, 1 up to 120 C, 2 automatic
        put(L"Picture", L"Turn", turns * 90);
        put(L"Picture", L"Mirror", mirror);
        put(L"Picture", L"Smooth", smooth);
        put(L"Picture", L"ColorScale", bar);
        put(L"Window", L"VideoScale", zoom);
        put(L"Picture", L"CameraWidth", camW); put(L"Picture", L"CameraHeight", camH);
        put(L"Picture", L"MarkHottest", mark[HOT]);
        put(L"Picture", L"MarkSpot", mark[SPOT]);
        put(L"Picture", L"MarkColdest", mark[COLD]);
        put(L"Picture", L"SpotX", (int)(spotX * 1000 + 0.5));
        put(L"Picture", L"SpotY", (int)(spotY * 1000 + 0.5));
        put(L"Graph", L"RememberState", rememberGraph);
        if (rememberGraph) put(L"Graph", L"Visible", graph);
        put(L"Graph", L"Source", source);
        put(L"Graph", L"TimeSpan", span);
        put(L"Display", L"Readings", read);
        put(L"Display", L"Fahrenheit", fahrenheit);
        put(L"Display", L"TextColor", hex(text));
        put(L"Display", L"BackColor", hex(back));
        put(L"Display", L"GraphColor", hex(trace));
        put(L"Display", L"Transparency", transparency);
        put(L"Display", L"TextOutline", outline);
        put(L"OBS", L"Port", webPort);
        put(L"Options", L"AutoCalibrate", autoCalibrate);
        put(L"Log", L"CameraLog", cameraLogOn);
    }
};

// ---------- state ----------
struct Sample { double t; float v[NSOURCES]; }; // always Celsius
static Config cfg;
static Link link_;
static WebServer web;
static LinkState state = LINK_OFF;
static thermal::Frame pic;                // turned and mirrored as shown; the readings come from here
static thermal::Frame view_;              // the same after the enhancement; only for drawing
static thermal::Point at[NSOURCES];       // where the readings are, as fractions of the shown picture
static float now_[NSOURCES], calm[NSOURCES]; // newest readings; the same but changing slowly enough to read
static double calmTime = 0;
static float scaleLo = 0, scaleHi = 1;    // temperatures of the first and last color
static bool have = false, hold = false, lock = false;
static std::wstring toast;                // short message over the picture
static DWORD paletteLut[1024];
static Tone tone;                         // which part of the colors each temperature gets
enum { SHADES = 16384 };
static DWORD shadeLut[SHADES];           // color of each temperature from scaleLo to scaleHi
static std::deque<Sample> samples;
static HWND wnd;
static HMENU menu, portMenu;
static std::vector<std::wstring> portIds;

static double now() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / f.QuadPart;
}
static Color col(COLORREF c, int a = 255) { return Color(a, GetRValue(c), GetGValue(c), GetBValue(c)); }
static COLORREF mix(COLORREF a, COLORREF b, double k) { // solid blend, so chroma keying stays clean
    auto m = [&](int x, int y) { return (int)(x + (y - x) * k); };
    return RGB(m(GetRValue(a), GetRValue(b)), m(GetGValue(a), GetGValue(b)), m(GetBValue(a), GetBValue(b)));
}
static double shown(double c) { return cfg.fahrenheit ? c * 1.8 + 32 : c; }
static const wchar_t* unit() { return cfg.fahrenheit ? L"\u00B0F" : L"\u00B0C"; }
static std::wstring degrees(double c, int dec = 1) {
    wchar_t b[32];
    double v = shown(c);
    if (fabs(v) < 0.5 * pow(10, -dec)) v = 0; // no "-0.0"
    swprintf(b, 32, L"%.*f", dec, v);
    return b;
}
static void buildPalette() {
    const Palette& p = PALETTES[cfg.palette];
    for (int i = 0; i < 1024; i++) {
        const double k = i / 1023.0 * (p.n - 1);
        const int j = min((int)k, p.n - 2);
        const COLORREF c = mix(p.c[j], p.c[j + 1], k - j);
        paletteLut[i] = 0xFF000000 | GetRValue(c) << 16 | GetGValue(c) << 8 | GetBValue(c);
    }
}

// ---------- drawing ----------

static float outlineWidth(float px) { return cfg.outline ? max(cfg.outline == 1 ? 1.6f : 3.f, px * (cfg.outline == 1 ? 0.10f : 0.20f)) : 0; }
static COLORREF contrast(COLORREF c) { // outline color: black around light text, white around dark text
    return GetRValue(c) * 3 + GetGValue(c) * 6 + GetBValue(c) > 1100 ? RGB(0, 0, 0) : RGB(255, 255, 255);
}

// Returns the width of the text.
static float label(Graphics& g, const std::wstring& s, float px, RectF r, StringAlignment ha, COLORREF c, int style = FontStyleBold, bool outline = true) {
    if (px < 4 || s.empty()) return 0;
    static FontFamily segoe(L"Segoe UI");
    const FontFamily* ff = segoe.IsAvailable() ? &segoe : FontFamily::GenericSansSerif();
    StringFormat sf(StringFormat::GenericTypographic());
    sf.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip | StringFormatFlagsMeasureTrailingSpaces);
    sf.SetAlignment(ha);
    sf.SetLineAlignment(StringAlignmentCenter);
    Font f(ff, px, style, UnitPixel);
    RectF box;
    g.MeasureString(s.c_str(), -1, &f, PointF(0, 0), &sf, &box);
    SolidBrush b(col(c));
    const float o = outline ? outlineWidth(px) : 0;
    if (o > 0) {
        GraphicsPath p;
        p.AddString(s.c_str(), -1, ff, style, px, r, &sf);
        Pen pen(col(contrast(c)), o);
        pen.SetLineJoin(LineJoinRound);
        g.DrawPath(&pen, &p);
        g.FillPath(&b, &p);
    } else g.DrawString(s.c_str(), -1, &f, r, &sf, &b);
    return box.Width;
}

static void roundRect(GraphicsPath& p, RectF r, float d) {
    d = min(d, min(r.Width, r.Height));
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    p.CloseFigure();
}
// Rounded box: see-through background, solid colored border
static void panel(Graphics& g, RectF r, COLORREF border, float line, float round = 0.16f) {
    GraphicsPath p;
    roundRect(p, r, min(r.Width, r.Height) * round);
    if (cfg.transparency < 100) {
        SolidBrush b(col(cfg.back, 255 - cfg.transparency * 255 / 100));
        g.FillPath(&b, &p);
    }
    Pen pen(col(border), line);
    g.DrawPath(&pen, &p);
}

// Seven-segment glyph in a cell of w x h. Bits: a b c d e f g = 1 2 4 8 16 32 64
static int segments(wchar_t c) {
    static const int d[] = {63, 6, 91, 79, 102, 109, 125, 7, 127, 111};
    if (c >= L'0' && c <= L'9') return d[c - L'0'];
    return c == L'-' ? 64 : c == L'O' ? 63 : c == L'L' ? 56 : c == L'U' ? 62 : 0;
}
static void glyph(Graphics& g, Brush* b, Pen* pen, wchar_t ch, float x, float y, float w, float h) {
    const float t = w * 0.19f, gap = t * 0.10f, k = t / 2, mid = h / 2;
    auto seg = [&](float x1, float y1, float x2, float y2) {
        PointF p[6];
        if (y1 == y2) {
            x1 += gap; x2 -= gap;
            p[0] = {x1, y1}; p[1] = {x1 + k, y1 - k}; p[2] = {x2 - k, y1 - k};
            p[3] = {x2, y1}; p[4] = {x2 - k, y1 + k}; p[5] = {x1 + k, y1 + k};
        } else {
            y1 += gap; y2 -= gap;
            p[0] = {x1, y1}; p[1] = {x1 + k, y1 + k}; p[2] = {x1 + k, y2 - k};
            p[3] = {x1, y2}; p[4] = {x1 - k, y2 - k}; p[5] = {x1 - k, y1 + k};
        }
        for (auto& q : p) { q.X += x + (mid - q.Y) * 0.06f; q.Y += y; } // slight slant
        if (pen) g.DrawPolygon(pen, p, 6);
        if (b) g.FillPolygon(b, p, 6);
    };
    const int m = segments(ch);
    const float L = k, R = w - k, T = k, B = h - k;
    if (m & 1) seg(L, T, R, T);
    if (m & 2) seg(R, T, R, mid);
    if (m & 4) seg(R, mid, R, B);
    if (m & 8) seg(L, B, R, B);
    if (m & 16) seg(L, mid, L, B);
    if (m & 32) seg(L, T, L, mid);
    if (m & 64) seg(L, mid, R, mid);
}
static std::wstring statusText() {
    switch (state) {
        case LINK_OPENING: return L"Connecting to the camera...";
        case LINK_NOT_FOUND: return L"No thermal camera found, retrying...";
        case LINK_BUSY: return L"The camera is in use by another program";
        case LINK_BLOCKED: return L"Windows blocks camera access. Settings > Privacy > Camera: allow desktop apps";
        case LINK_UNSUPPORTED: return L"This camera has no temperature data this program can read";
        case LINK_NO_DLL: return L"libusbK.dll is missing. Reinstall the Infiray software";
        case LINK_WAITING: return L"No picture from the camera. Try plugging it in again";
        case LINK_UNREADABLE: return cameraLogOn ? L"Camera data not readable, see camera-log.txt" : L"Camera data not readable (Help menu: log)";
        case LINK_OK: return L"";
        default: return L"Disconnected. Right-click to pick a camera";
    }
}

// ---------- picture ----------
struct ImageLayout { RectF pic, bar; float px; };
static int picW() { return cfg.turns & 1 ? cfg.camH : cfg.camW; } // as shown, before the first picture too
static int picH() { return cfg.turns & 1 ? cfg.camW : cfg.camH; }
static float barWidth(float px) { return cfg.bar ? px * 4.6f : 0; }
static ImageLayout placeImage(RectF r, float px, float w, float h) {
    ImageLayout l;
    l.px = px;
    const float x = floorf(r.X + (r.Width - barWidth(px) - w) / 2), y = floorf(r.Y + (r.Height - h) / 2);
    l.pic = RectF(x, y, w, h);
    l.bar = RectF(x + w + px * 0.6f, y, px * 0.9f, h);
    return l;
}
static void buildShades() { for (int i = 0; i < SHADES; i++) shadeLut[i] = paletteLut[(int)(tone.color((float)i / (SHADES - 1)) * 1023)]; }
// Temperatures are enlarged first and colored afterwards, which keeps edges and colors clean
static void drawPixels(DWORD* bits, int W, int H, RectF r) {
    const int x0 = (int)r.X, y0 = (int)r.Y, w = (int)r.Width, h = (int)r.Height;
    const float k = (SHADES - 1) / max(0.01f, scaleHi - scaleLo);
    buildShades();
    struct Col { int at[4]; float k[4]; }; // four source pixels and their weights
    auto map = [](int i, int n, int src) {
        Col c = {};
        const float s = (i + 0.5f) * src / n;
        if (!cfg.smooth) { c.at[0] = min(src - 1, (int)s); c.k[0] = 1; return c; }
        const float q = s - 0.5f, f = floorf(q);
        for (int j = 0; j < 4; j++) c.at[j] = max(0, min(src - 1, (int)f + j - 1));
        if (cfg.enhance) enhance::cubic(q - f, c.k);
        else { c.k[1] = 1 - (q - f); c.k[2] = q - f; }
        return c;
    };
    std::vector<Col> cols(w);
    for (int x = 0; x < w; x++) cols[x] = map(x, w, view_.w);
    std::vector<float> line(view_.w);
    for (int y = 0; y < h; y++) {
        if (y0 + y < 0 || y0 + y >= H) continue;
        const Col v = map(y, h, view_.h);
        const float* R[4];
        for (int j = 0; j < 4; j++) R[j] = &view_.t[(size_t)v.at[j] * view_.w];
        for (int x = 0; x < view_.w; x++) line[x] = (v.k[0] * R[0][x] + v.k[1] * R[1][x] + v.k[2] * R[2][x] + v.k[3] * R[3][x] - scaleLo) * k;
        DWORD* o = bits + (size_t)(y0 + y) * W + x0;
        for (int x = 0; x < w && x0 + x < W; x++) {
            const Col& c = cols[x];
            const float t = c.k[0] * line[c.at[0]] + c.k[1] * line[c.at[1]] + c.k[2] * line[c.at[2]] + c.k[3] * line[c.at[3]];
            o[x] = shadeLut[t <= 0 ? 0 : t >= SHADES - 1 ? SHADES - 1 : (int)t];
        }
    }
}
static void drawMarker(Graphics& g, const ImageLayout& l, int i) {
    const float s = l.px * 0.75f, x = l.pic.X + (float)at[i].x * l.pic.Width, y = l.pic.Y + (float)at[i].y * l.pic.Height;
    Pen dark(Color(220, 0, 0, 0), max(3.5f, s * 0.42f)), light(col(SOURCE_COLORS[i]), max(1.6f, s * 0.18f));
    for (Pen* p : {&dark, &light}) {
        g.DrawLine(p, x - s, y, x - s * 0.3f, y); g.DrawLine(p, x + s * 0.3f, y, x + s, y);
        g.DrawLine(p, x, y - s, x, y - s * 0.3f); g.DrawLine(p, x, y + s * 0.3f, x, y + s);
    }
    // The number goes beside the cross, on the side where there is room
    const float w = l.px * 5, h = l.px * 1.3f;
    const bool left = x + s + w > l.pic.X + l.pic.Width;
    const float ty = max(l.pic.Y, min(l.pic.Y + l.pic.Height - h, y - s - h * 0.6f));
    label(g, degrees(calm[i]) + L"\u00B0", l.px * 1.1f, RectF(left ? x - s * 0.7f - w : x + s * 0.7f, ty, w, h),
          left ? StringAlignmentFar : StringAlignmentNear, SOURCE_COLORS[i]);
}
static void drawImageText(Graphics& g, const ImageLayout& l) {
    const float px = l.px;
    if (!have) {
        SolidBrush b(Color(90, 0, 0, 0));
        g.FillRectangle(&b, l.pic);
        const std::wstring s = statusText(); // wrapped to two lines when long
        const size_t cut = s.size() > 34 ? s.find(L' ', s.size() / 2) : s.npos;
        const float h = px * 1.8f, y = l.pic.Y + l.pic.Height / 2 - (cut == s.npos ? h / 2 : h);
        label(g, s.substr(0, cut), px * 1.15f, RectF(l.pic.X, y, l.pic.Width, h), StringAlignmentCenter, cfg.text);
        if (cut != s.npos) label(g, s.substr(cut + 1), px * 1.15f, RectF(l.pic.X, y + h, l.pic.Width, h), StringAlignmentCenter, cfg.text);
        return;
    }
    for (int i : {COLD, SPOT, HOT}) if (cfg.mark[i]) drawMarker(g, l, i);
    std::wstring flags;
    if (hold) flags = L"HOLD";
    if (lock) flags += flags.empty() ? L"LOCK" : L"  LOCK";
    label(g, flags, px, RectF(l.pic.X + px * 0.5f, l.pic.Y + px * 0.3f, l.pic.Width, px * 1.4f), StringAlignmentNear, RGB(255, 255, 255));
    if (!toast.empty())
        label(g, toast, px, RectF(l.pic.X, l.pic.Y + l.pic.Height - px * 1.9f, l.pic.Width, px * 1.5f), StringAlignmentCenter, RGB(255, 255, 255));
    if (!cfg.bar) return;
    const COLORREF white = contrast(cfg.back) == RGB(0, 0, 0) ? RGB(20, 24, 30) : RGB(235, 240, 246);
    const float tx = l.bar.X + l.bar.Width + px * 0.35f, tw = px * 3.4f;
    const int n = max(1, min(8, (int)(l.bar.Height / (px * 3))));
    for (int i = 0; i <= n; i++) {
        const float y = l.bar.Y + l.bar.Height * i / n;
        const float ty = max(l.bar.Y, min(l.bar.Y + l.bar.Height - px * 1.2f, y - px * 0.6f));
        label(g, degrees(scaleLo + (scaleHi - scaleLo) * tone.temperature(1 - (float)i / n)), px * 0.85f, RectF(tx, ty, tw, px * 1.2f), StringAlignmentNear,
              white, cfg.outline ? FontStyleBold : FontStyleRegular);
    }
}
static void drawBar(DWORD* bits, int W, int H, RectF r) {
    const int x0 = (int)r.X, y0 = (int)r.Y, w = (int)r.Width, h = (int)r.Height;
    for (int y = max(0, -y0); y < h && y0 + y < H; y++)
        for (int x = 0; x < w && x0 + x < W; x++) bits[(size_t)(y0 + y) * W + x0 + x] = paletteLut[1023 - y * 1023 / max(1, h - 1)];
}

// ---------- readings ----------
static void drawNumber(Graphics& g, RectF a, std::wstring s, COLORREF c, bool live) {
    // Sign + 4 digits + point + unit, always the same size so nothing jumps
    float h = a.Height * 0.92f, w = h * 0.54f, pitch = w * 1.36f;
    const float need = pitch * 4 + w * 0.5f + w * 1.25f;
    if (need > a.Width) { const float k = a.Width / need; h *= k; w *= k; pitch *= k; }
    const float unitW = w * 1.25f, y = a.Y + (a.Height - h) / 2, right = a.X + a.Width - unitW;
    const float dot = w * 0.21f;
    const COLORREF ink = live ? c : mix(cfg.back, c, 0.35);
    auto digits = [&](Brush* b, Pen* pen) {
        float x = right;
        for (int i = (int)s.size() - 1; i >= 0; i--) {
            if (s[i] == L'.') { // the point sits in the gap between two digits
                const RectF d(x - dot * 0.5f - h * 0.03f, y + h - dot, dot, dot);
                if (pen) g.DrawEllipse(pen, d);
                if (b) g.FillEllipse(b, d);
                continue;
            }
            x -= pitch;
            glyph(g, b, pen, s[i], x + (pitch - w) / 2, y, w, h);
        }
    };
    if (cfg.outline) {
        Pen pen(col(contrast(c)), max(2.f, w * (cfg.outline == 1 ? 0.10f : 0.18f)));
        pen.SetLineJoin(LineJoinRound);
        digits(NULL, &pen);
    }
    SolidBrush b(col(ink));
    digits(&b, NULL);
    label(g, unit(), h * 0.36f, RectF(right + w * 0.12f, y - h * 0.04f, unitW, h * 0.42f), StringAlignmentNear, ink);
}
static void drawReadings(Graphics& g, RectF r) {
    const bool rows = r.Width < r.Height * 1.6f; // under each other in a tall panel
    const float cw = rows ? r.Width : r.Width / 3, ch = rows ? r.Height / 3 : r.Height;
    for (int i = 0; i < NSOURCES; i++) {
        RectF c(r.X + (rows ? 0 : cw * i), r.Y + (rows ? ch * i : 0), cw, ch);
        const float m = min(cw, ch) * 0.05f;
        c.Inflate(-m, -m);
        const float top = min(c.Height * 0.30f, c.Width * 0.17f);
        label(g, READ_NAMES[i], top * 0.78f, RectF(c.X, c.Y, c.Width, top), rows ? StringAlignmentNear : StringAlignmentCenter,
              i == SPOT ? cfg.text : SOURCE_COLORS[i]);
        drawNumber(g, RectF(c.X, c.Y + top, c.Width, c.Height - top), have ? degrees(calm[i]) : L"---.-", cfg.text, have);
    }
}

// ---------- graph ----------
struct GraphView {
    RectF all, plot;          // the panel's inside, and the area of the line
    float px = 0, axisW = 0;
    double lo = 0, hi = 0;
    bool any = false;
    float y(double v) const { return plot.Y + (float)((hi - v) / (hi - lo)) * plot.Height; }
    bool usable() const { return plot.Width >= 20 && plot.Height >= 15; }
};
static double value(const Sample& s) { return shown(s.v[cfg.source]); }

static GraphView graphView(RectF r) {
    GraphView gv;
    gv.all = r;
    const float px = gv.px = max(12.f, min(r.Height * 0.10f, r.Width * 0.030f));
    gv.axisW = px * 5.4f;
    gv.plot = RectF(r.X, r.Y + px * 2.0f, r.Width - gv.axisW, r.Height - px * 2.0f);
    const double t0 = now() - cfg.span;
    double lo = 0, hi = 0;
    for (size_t i = 0; i < samples.size(); i++) {
        if (i + 1 < samples.size() && samples[i + 1].t < t0) continue; // fully off screen
        const double v = value(samples[i]);
        if (!gv.any) { lo = hi = v; gv.any = true; }
        lo = min(lo, v); hi = max(hi, v);
    }
    // At least 2 degrees high, so sensor noise does not fill the graph, with room for the numbers at the peaks
    const double span = max(hi - lo, 2.0), c = (lo + hi) / 2;
    const double room = min(0.35, 1.9 * px / max(1.f, gv.plot.Height)), all = span * 1.08 / (1 - room);
    const bool low = cfg.source == COLD; // its peaks point down
    gv.lo = c - span / 2 - all * (low ? room : 0.05);
    gv.hi = gv.lo + all;
    return gv;
}

// The turning points worth a number: the line rose to them and fell again by a clear amount.
// For the coldest point it is the other way round. All samples are searched, so a number stays until its peak has left.
static std::vector<size_t> peaks(const GraphView& gv) {
    std::vector<size_t> out;
    if (samples.empty()) return out;
    const double sign = cfg.source == COLD ? -1 : 1, clear = max(cfg.fahrenheit ? 1.8 : 1.0, (gv.hi - gv.lo) * 0.10);
    size_t top = 0, bottom = 0;
    bool rising = true;
    for (size_t i = 1; i < samples.size(); i++) {
        if (samples[i].t - samples[i - 1].t > 2) { // the camera was off
            if (rising && sign * (value(samples[top]) - value(samples[bottom])) >= clear) out.push_back(top);
            top = bottom = i; rising = true;
            continue;
        }
        const double v = sign * value(samples[i]);
        if (rising) {
            if (v > sign * value(samples[top])) top = i;
            else if (v <= sign * value(samples[top]) - clear) { out.push_back(top); rising = false; bottom = i; }
        } else {
            if (v < sign * value(samples[bottom])) bottom = i;
            else if (v >= sign * value(samples[bottom]) + clear) { rising = true; top = i; }
        }
    }
    return out;
}

static void drawAxes(Graphics& g, const GraphView& gv) {
    const RectF r = gv.all, p = gv.plot;
    const float px = gv.px;
    const COLORREF white = contrast(cfg.back) == RGB(0, 0, 0) ? RGB(20, 24, 30) : RGB(235, 240, 246), dim = mix(cfg.back, white, cfg.outline ? 0.88 : 0.7);
    const int small = cfg.outline ? FontStyleBold : FontStyleRegular; // thin letters drown in their outline

    // Title and unit at the top left, time span at the top right
    const RectF head(r.X, r.Y, r.Width, px * 1.7f);
    const float tw = label(g, SOURCE_NAMES[cfg.source], px * 1.25f, head, StringAlignmentNear, white, FontStyleRegular);
    label(g, unit(), px * 1.1f, RectF(r.X + tw + px * 0.5f, head.Y, r.Width, head.Height), StringAlignmentNear, dim, small);
    const int n = (int)(std::find(std::begin(SPANS), std::end(SPANS), cfg.span) - std::begin(SPANS));
    label(g, SPAN_NAMES[n], px, head, StringAlignmentFar, dim, small);
    if (!gv.usable()) return;

    // Box with the value scale on its right side
    const RectF box(p.X, p.Y, r.X + r.Width - p.X, p.Height);
    GraphicsPath frame;
    roundRect(frame, box, min(box.Width, box.Height) * 0.14f);
    Pen border(col(cfg.trace, 150), 1), sep(col(cfg.trace, 110), 1), grid(col(white, 45), 1);
    const float tx = p.X + p.Width, th = px * 1.6f;
    const float tagY = have ? max(p.Y + th / 2 + 1, min(p.Y + p.Height - th / 2 - 1, gv.y(shown(calm[cfg.source])))) : -1000;
    if (gv.any) {
        const double lo = gv.lo, hi = gv.hi;
        const double want = (hi - lo) / max(2.f, min(8.f, p.Height / (px * 1.4f)));
        const double mag = pow(10, floor(log10(want)));
        const double step = mag * (want / mag <= 1 ? 1 : want / mag <= 2 ? 2 : want / mag <= 2.5 && mag >= 10 ? 2.5 : want / mag <= 5 ? 5 : 10);
        for (double v = ceil(lo / step) * step; v <= hi; v += step) {
            const float y = gv.y(v);
            if (y < p.Y + px * 0.8f || y > p.Y + p.Height - px * 0.8f) continue;
            g.DrawLine(&grid, p.X + 1, y, tx, y);
            if (fabs(y - tagY) < px * 1.4f) continue;
            wchar_t b[32];
            swprintf(b, 32, L"%.*f", step < 0.99 ? 1 : 0, fabs(v) < step / 2 ? 0.0 : v);
            label(g, b, px, RectF(tx + px * 0.4f, y - px, gv.axisW, px * 2), StringAlignmentNear, dim, small);
        }
    }
    g.DrawLine(&sep, tx, p.Y, tx, p.Y + p.Height);
    g.DrawPath(&border, &frame);
    if (have) { // the current value
        const RectF t(tx, tagY - th / 2, gv.axisW, th);
        GraphicsPath tp;
        roundRect(tp, t, th * 0.35f);
        SolidBrush tb(col(cfg.trace));
        g.FillPath(&tb, &tp);
        label(g, degrees(calm[cfg.source]) + L" " + unit(), px, t, StringAlignmentCenter, contrast(cfg.trace), FontStyleBold, false);
    }
}

// Text that is drawn on every frame is drawn once and then copied
static void quickLabel(Graphics& g, const std::wstring& s, float size, RectF r, COLORREF c) {
    static auto& made = *new std::map<std::wstring, std::unique_ptr<Bitmap>>; // never freed: GDI+ is gone when the program ends
    const int m = (int)ceilf(outlineWidth(size)) + 1, w = (int)ceilf(r.Width) + 2 * m, h = (int)ceilf(r.Height) + 2 * m;
    const std::wstring key = s + L'/' + std::to_wstring((int)(size * 16)) + L'/' + std::to_wstring(c) + L'/' + std::to_wstring(cfg.outline);
    if (made.size() > 200) made.clear();
    auto& b = made[key];
    if (!b) {
        b.reset(new Bitmap(w, h, PixelFormat32bppPARGB));
        Graphics t(b.get());
        t.SetSmoothingMode(SmoothingModeAntiAlias);
        t.SetPixelOffsetMode(PixelOffsetModeHalf);
        t.SetTextRenderingHint(TextRenderingHintAntiAlias);
        label(t, s, size, RectF((float)m, (float)m, r.Width, r.Height), StringAlignmentCenter, c);
    }
    g.DrawImage(b.get(), (INT)floorf(r.X + 0.5f) - m, (INT)floorf(r.Y + 0.5f) - m, (INT)b->GetWidth(), (INT)b->GetHeight());
}

static void drawLine(Graphics& g, const GraphView& gv) {
    if (!gv.usable()) return;
    const RectF p = gv.plot;
    const double t0 = now() - cfg.span;
    GraphicsPath clip; // follows the rounded corners of the box
    roundRect(clip, RectF(p.X, p.Y, gv.all.X + gv.all.Width - p.X, p.Height), min(gv.all.Width, p.Height) * 0.14f);
    g.SetClip(&clip);
    g.SetClip(p, CombineModeIntersect);
    const float line = max(2.f, gv.all.Height * 0.013f);
    Pen pen(col(cfg.trace), line), halo(col(contrast(cfg.trace)), line + (cfg.outline == 1 ? 2.f : 4.f));
    pen.SetLineJoin(LineJoinRound);
    halo.SetLineJoin(LineJoinRound);
    SolidBrush fill(col(cfg.trace, 45));
    std::vector<PointF> pts;
    auto flush = [&] {
        if (pts.size() > 1) {
            std::vector<PointF> area(pts);
            area.push_back(PointF(pts.back().X, p.Y + p.Height));
            area.push_back(PointF(pts.front().X, p.Y + p.Height));
            g.FillPolygon(&fill, area.data(), (int)area.size());
            if (cfg.outline) g.DrawLines(&halo, pts.data(), (int)pts.size());
            g.DrawLines(&pen, pts.data(), (int)pts.size());
        }
        pts.clear();
    };
    // Long spans hold more samples than pixels: average the ones that share about 1.5 pixels, but keep short spikes.
    // The groups are tied to the clock, so the line does not shimmer while it moves.
    const double group = cfg.span / max(20.f, p.Width) * 1.5;
    double sumT = 0, sumV = 0, slot = -1;
    int n = 0;
    size_t a = 0, b = 0; // lowest and highest sample of the group
    auto px = [&](double t) { return p.X + (float)((t - t0) / cfg.span) * p.Width; };
    auto push = [&] {
        if (n && value(samples[b]) - value(samples[a]) > (gv.hi - gv.lo) * 0.03) {
            for (size_t k : {min(a, b), max(a, b)}) pts.push_back(PointF(px(samples[k].t), gv.y(value(samples[k]))));
        } else if (n) pts.push_back(PointF(px(sumT / n), gv.y(sumV / n)));
        n = 0; sumT = sumV = 0;
    };
    for (size_t i = 0; i < samples.size(); i++) {
        if (samples[i].t < t0 - 2 * group && i + 1 < samples.size() && samples[i + 1].t < t0 - 2 * group) continue;
        if (i && samples[i].t - samples[i - 1].t > 2) { push(); flush(); } // the camera was off
        const double k = floor(samples[i].t / group);
        if (k != slot) { push(); slot = k; }
        if (!n || value(samples[i]) < value(samples[a])) a = i;
        if (!n || value(samples[i]) > value(samples[b])) b = i;
        sumT += samples[i].t; sumV += value(samples[i]); n++;
    }
    push();
    // Hold the newest value up to "now" so the line moves on every frame
    if (!pts.empty() && have && !hold) pts.push_back(PointF(p.X + p.Width, pts.back().Y));
    flush();

    // Numbers at the peaks, the most extreme ones first; one that would cover another is left out
    std::vector<size_t> top = peaks(gv);
    const bool low = cfg.source == COLD;
    std::stable_sort(top.begin(), top.end(), [&](size_t x, size_t y) { return low ? value(samples[x]) < value(samples[y]) : value(samples[x]) > value(samples[y]); });
    const float size = gv.px * 1.1f, h = size * 1.25f, dot = max(2.5f, line * 1.1f);
    const COLORREF white = contrast(cfg.back) == RGB(0, 0, 0) ? RGB(20, 24, 30) : RGB(235, 240, 246);
    std::vector<RectF> used;
    for (size_t i : top) {
        const std::wstring s = degrees(samples[i].v[cfg.source]) + L"\u00B0";
        const float w = size * 0.6f * s.size(), x = px(samples[i].t), y = gv.y(value(samples[i]));
        if (x < p.X - w) continue;
        const float left = min(x - w / 2, p.X + p.Width - w - 2), above = low ? y + dot + 1 : y - dot - h - 1;
        const RectF box(left, max(p.Y, min(p.Y + p.Height - h, above)), w, h);
        bool free = true;
        for (auto& u : used) free = free && !u.IntersectsWith(box);
        if (!free) continue;
        used.push_back(box);
        SolidBrush fillDot(col(white));
        Pen ring(col(contrast(white)), 1.2f);
        g.FillEllipse(&fillDot, x - dot, y - dot, 2 * dot, 2 * dot);
        g.DrawEllipse(&ring, x - dot, y - dot, 2 * dot, 2 * dot);
        quickLabel(g, s, size, box, white);
    }
    g.ResetClip();
}

// ---------- surfaces ----------
struct Surface { // off-screen picture with transparency (premultiplied)
    HDC dc = NULL; HBITMAP bmp = NULL; HGDIOBJ old = NULL; DWORD* bits = NULL; int w = 0, h = 0;
    void fit(int nw, int nh) {
        if (w == nw && h == nh) return;
        if (dc) { SelectObject(dc, old); DeleteObject(bmp); DeleteDC(dc); }
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = w = nw; bi.bmiHeader.biHeight = -(h = nh);
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        dc = CreateCompatibleDC(NULL);
        bmp = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void**)&bits, NULL, 0);
        old = SelectObject(dc, bmp);
    }
};
static unsigned version = 1; // goes up when text, digits, axes or settings change
static int windowView() { return VIEW_IMAGE | (cfg.read ? VIEW_READ : 0) | (cfg.graph ? VIEW_GRAPH : 0); }

struct Layout { RectF image, read, graph; ImageLayout in; bool wide; };
// The outline follows the camera picture: this is the size it takes around a picture w pixels wide
struct Box { float w, h, px, W, H; };
static Box boxFor(float w) {
    Box b;
    b.w = max(1.f, floorf(w)); b.h = max(1.f, roundf(b.w * picH() / picW()));
    b.px = max(11.f, max(b.w, b.h * 0.8f) * 0.036f);
    const float m = max(5.f, roundf(max(b.w, b.h) * 0.027f));
    b.W = ceilf(b.w + 2 * m + barWidth(b.px)); b.H = b.h + 2 * m;
    return b;
}
// The largest one with this much room. "below" is the height needed under it, as a share of its width.
static Box largestBox(float W, float H, float below = 0) {
    float lo = 1, hi = max(2.f, W);
    while (hi - lo > 0.5f) {
        const float w = (lo + hi) / 2;
        const Box b = boxFor(w);
        (b.W <= W && b.H + b.W * below <= H ? lo : hi) = w;
    }
    return boxFor(lo);
}
static const float READ_SHARE = 0.19f, GRAPH_MIN = 0.2f; // height of the numbers per width; of the graph per window height
static bool isWide(float w, float h, int view) { return view & VIEW_IMAGE && view & (VIEW_READ | VIEW_GRAPH) && w > h * 1.7f; }
static Layout arrange(RectF all, int view, float gap) {
    Layout l = {all, all, all, {}, false};
    const bool im = view & VIEW_IMAGE, rd = view & VIEW_READ, gr = view & VIEW_GRAPH;
    if (isWide(all.Width, all.Height, view)) { // numbers and graph beside the picture
        const Box b = largestBox(all.Width * 0.64f, all.Height);
        const float y = floorf(all.Y + (all.Height - b.H) / 2);
        l.wide = true;
        l.image = RectF(all.X, y, b.W, b.H);
        l.in = placeImage(l.image, b.px, b.w, b.h);
        RectF side(all.X + b.W + gap, y, all.Width - b.W - gap, b.H);
        l.read = l.graph = side;
        if (rd && gr) {
            l.read.Height = min(side.Height * 0.4f, side.Width * 0.32f);
            l.graph.Y += l.read.Height + gap; l.graph.Height -= l.read.Height + gap;
        }
        return l;
    }
    if (!im) {
        if (rd && gr) {
            l.read.Height = min(all.Height * 0.20f, all.Width * READ_SHARE);
            l.graph.Height = all.Height - l.read.Height - gap;
            l.graph.Y = all.Y + all.Height - l.graph.Height;
        }
        return l;
    }
    // One column as wide as the box around the picture. The graph takes the height that is left.
    const float gaps = (rd ? gap : 0) + (gr ? gap : 0);
    const Box b = largestBox(all.Width, all.Height - gaps - (gr ? all.Height * GRAPH_MIN : 0), rd ? READ_SHARE : 0);
    const float read = rd ? floorf(b.W * READ_SHARE) : 0;
    const float x = floorf(all.X + (all.Width - b.W) / 2);
    float y = gr ? all.Y : floorf(all.Y + max(0.f, all.Height - b.H - read - gaps) / 2);
    l.image = RectF(x, y, b.W, b.H);
    l.in = placeImage(l.image, b.px, b.w, b.h);
    y += b.H + gap;
    if (rd) { l.read = RectF(x, y, b.W, read); y += read + gap; }
    if (gr) l.graph = RectF(x, y, b.W, all.Y + all.Height - y);
    return l;
}
static float lineFor(int w, int h) { return max(1.5f, min(w, h) * 0.004f); }
static float edgeFor(int w, int h) { return lineFor(w, h) / 2 + 1; }
static float gapFor(int w, int h) { return max(4.f, min(w, h) * 0.015f); }
static RectF inside(RectF r) {
    const float m = max(5.f, min(r.Width, r.Height) * 0.06f);
    return RectF(r.X + m * 1.3f, r.Y + m, r.Width - 2.6f * m, r.Height - 2 * m);
}


// The other way round: the video has a fixed size and the window gets the size that takes
struct Fixed { Layout l; int w, h; };
static float zoomNow = 0; // the chosen size, or less when the screen is too small for it
static Fixed fixedLayout(int view, float zoom) {
    Fixed f = {};
    const float w = floorf(zoom * picW()), h = roundf(w * picH() / picW());
    const float px = max(11.f, max(w, h * 0.8f) * 0.036f), m = roundf(zoom * 7), gap = roundf(zoom * 2 + 2), W = ceilf(w + 2 * m + barWidth(px));
    f.l.image = RectF(2, 2, W, h + 2 * m);
    f.l.in = placeImage(f.l.image, px, w, h);
    float y = f.l.image.GetBottom();
    if (view & VIEW_READ) { f.l.read = RectF(2, y + gap, W, floorf(W * 0.19f)); y = f.l.read.GetBottom(); }
    if (view & VIEW_GRAPH) { f.l.graph = RectF(2, y + gap, W, floorf(W * 0.38f)); y = f.l.graph.GetBottom(); }
    f.w = (int)W + 4; f.h = (int)y + 2;
    return f;
}

// One place the overlay is shown: the window, or one of the pages for OBS.
struct Canvas {
    Surface base, still, frame; // backdrop and boxes; everything but the line; the finished picture
    GraphView shownGraph;
    RectF picture;           // where the camera picture is, for clicks
    unsigned drawn = 0;
    std::vector<float> look; // what the backdrop and boxes were drawn for
    // backdrop: 0 transparent, 1 checkerboard (stands for "see-through" in a normal window), 2 background color
    void render(int w, int h, int view, int backdrop, float zoom = 0) {
        if (!still.bits || still.w != w || still.h != h) { base.fit(w, h); still.fit(w, h); frame.fit(w, h); drawn = 0; look.clear(); }
        if (!base.bits || !still.bits || !frame.bits) return;
        const float line = lineFor(w, h), o = edgeFor(w, h), gap = gapFor(w, h);
        Layout l;
        if (zoom) {
            Fixed f = fixedLayout(view, zoom);
            const float dx = (float)max(0, (w - f.w) / 2), dy = (float)max(0, (h - f.h) / 2); // when Windows makes the window larger
            for (RectF* q : {&f.l.image, &f.l.read, &f.l.graph, &f.l.in.pic, &f.l.in.bar}) q->Offset(dx, dy);
            l = f.l;
        } else l = arrange(RectF(o, o, w - 2 * o, h - 2 * o), view, gap);
        const ImageLayout il = l.in;
        GraphView gv;
        bool stale = drawn != version;
        if (view & VIEW_GRAPH) {
            gv = graphView(inside(l.graph));
            if (gv.lo != shownGraph.lo || gv.hi != shownGraph.hi || gv.any != shownGraph.any) stale = true;
            shownGraph = gv;
        }
        if (stale) {
            const std::vector<float> want = {(float)view, (float)backdrop, (float)cfg.transparency, (float)cfg.back, (float)cfg.text,
                                             (float)cfg.trace, l.image.X, l.image.Y, l.image.Width, l.image.Height,
                                             l.read.X, l.read.Y, l.read.Width, l.read.Height,
                                             l.graph.X, l.graph.Y, l.graph.Width, l.graph.Height};
            if (look != want) {
                look = want;
                Bitmap b(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)base.bits);
                Graphics g(&b);
                g.SetSmoothingMode(SmoothingModeAntiAlias);
                g.SetPixelOffsetMode(PixelOffsetModeHalf);
                g.Clear(cfg.transparency && backdrop != 2 ? Color(0, 0, 0, 0) : col(cfg.back));
                if (backdrop == 1 && cfg.transparency) {
                    HatchBrush hb(HatchStyleLargeCheckerBoard, Color(255, 70, 74, 80), Color(255, 92, 96, 102));
                    g.FillRectangle(&hb, 0, 0, w, h);
                }
                if (view & VIEW_IMAGE) panel(g, l.image, cfg.text, line, 0.05f);
                if (view & VIEW_READ) panel(g, l.read, cfg.text, line);
                if (view & VIEW_GRAPH) panel(g, l.graph, cfg.trace, line);
                g.Flush(FlushIntentionSync);
            }
            memcpy(still.bits, base.bits, (size_t)w * h * 4);
            Bitmap b(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)still.bits);
            Graphics g(&b);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(PixelOffsetModeHalf);
            g.SetTextRenderingHint(TextRenderingHintAntiAlias);
            if (view & VIEW_IMAGE) {
                picture = il.pic;
                if (have) {
                    g.Flush(FlushIntentionSync);
                    drawPixels(still.bits, w, h, il.pic);
                    if (cfg.bar) drawBar(still.bits, w, h, il.bar);
                }
                drawImageText(g, il);
            }
            if (view & VIEW_READ) drawReadings(g, inside(l.read));
            if (view & VIEW_GRAPH) drawAxes(g, gv);
            g.Flush(FlushIntentionSync);
            drawn = version;
        }
        memcpy(frame.bits, still.bits, (size_t)w * h * 4);
        if (view & VIEW_GRAPH) {
            Bitmap b(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)frame.bits);
            Graphics g(&b);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(PixelOffsetModeHalf);
            drawLine(g, gv);
            g.Flush(FlushIntentionSync);
        }
    }
};
static Canvas winCanvas, webCanvas[VIEW_ALL + 1];

static void paint(HDC dc, int w, int h) {
    winCanvas.render(w, h, windowView(), 1, cfg.zoom ? zoomNow : 0);
    BitBlt(dc, 0, 0, w, h, winCanvas.frame.dc, 0, 0, SRCCOPY);
}
// Without title bar and menu the window itself is see-through
static void presentLayered() {
    RECT r;
    GetWindowRect(wnd, &r);
    const int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0 || IsIconic(wnd)) return;
    winCanvas.render(w, h, windowView(), 0, cfg.zoom ? zoomNow : 0);
    DWORD* p = winCanvas.frame.bits;
    if (!p) return;
    for (int i = 0; i < w * h; i++) if (!(p[i] >> 24)) p[i] = 0x01000000; // fully clear pixels would let clicks through
    POINT zero = {0, 0};
    SIZE sz = {w, h};
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(wnd, NULL, NULL, &sz, winCanvas.frame.dc, &zero, 0, &bf, ULW_ALPHA);
}
static void renderJob(RenderJob& j) {
    const int view = j.view == VIEW_ALL ? windowView() : j.view;
    const bool moving = (view & VIEW_GRAPH) && state == LINK_OK;
    j.version = version;
    if (!moving && j.have == version) return;
    Canvas& c = webCanvas[j.view];
    c.render(j.w, j.h, view, 0);
    if (!c.frame.bits) return;
    const size_t n = (size_t)j.w * j.h;
    j.rgba.resize(n * 4);
    BYTE* o = j.rgba.data();
    for (size_t i = 0; i < n; i++, o += 4) {
        const DWORD p = c.frame.bits[i], a = p >> 24;
        DWORD R = p >> 16 & 255, G = p >> 8 & 255, B = p & 255;
        if (a && a < 255) { R = min(255ul, (R * 255 + a / 2) / a); G = min(255ul, (G * 255 + a / 2) / a); B = min(255ul, (B * 255 + a / 2) / a); }
        o[0] = (BYTE)R; o[1] = (BYTE)G; o[2] = (BYTE)B; o[3] = (BYTE)a;
    }
    j.changed = true;
}

// ---------- actions ----------
static bool presentPosted = false;
static void showFrame() { // the line moved; repaint soon
    if (!cfg.clean) InvalidateRect(wnd, NULL, FALSE);
    else if (!presentPosted) presentPosted = PostMessageW(wnd, WM_PRESENT, 0, 0);
}
static void redraw() { version++; showFrame(); }
static void updateTimer() {
    // ~60 frames per second while the graph moves, otherwise only redraw on new readings
    if (cfg.graph && state == LINK_OK) SetTimer(wnd, TIMER_FRAME, 15, NULL);
    else KillTimer(wnd, TIMER_FRAME);
}
static enhance::Enhancer enhancer; // for a picture on hold; new ones arrive enhanced
static void clearReadings() { have = false; hold = false; calmTime = 0; pic = view_ = thermal::Frame(); enhancer.reset(); SetWindowTextW(wnd, APP); }
static void setState(LinkState s) {
    state = s;
    if (s != LINK_OK) clearReadings();
    updateTimer();
    redraw();
}
static void connectTo(const std::wstring& port) {
    if (port != cfg.port) { cfg.port = port; cfg.save(); }
    samples.clear();
    link_.open(wnd, port);
    setState(LINK_OPENING);
}
static void showToast(const std::wstring& s) { toast = s; SetTimer(wnd, TIMER_TOAST, 2500, NULL); redraw(); }

static void updateTone(float speed) { tone.update(pic.t, scaleLo, scaleHi, SENSE_AMOUNT[cfg.sense], speed); }
// Reads the hottest, coldest and chosen point of the picture and adapts the colors
static void measure(bool newFrame) {
    if (!pic.w) return;
    size_t hi = 0, lo = 0;
    for (size_t i = 1; i < pic.t.size(); i++) { if (pic.t[i] > pic.t[hi]) hi = i; if (pic.t[i] < pic.t[lo]) lo = i; }
    auto where = [](size_t i) { return thermal::Point{(i % pic.w + 0.5) / pic.w, (i / pic.w + 0.5) / pic.h}; };
    at[HOT] = where(hi); at[COLD] = where(lo);
    at[SPOT] = thermal::toScreen({cfg.spotX, cfg.spotY}, cfg.turns, cfg.mirror);
    const int sx = min(pic.w - 1, (int)(at[SPOT].x * pic.w)), sy = min(pic.h - 1, (int)(at[SPOT].y * pic.h));
    float sum = 0; int n = 0; // average of 3 x 3 pixels
    for (int y = max(0, sy - 1); y <= min(pic.h - 1, sy + 1); y++)
        for (int x = max(0, sx - 1); x <= min(pic.w - 1, sx + 1); x++) { sum += pic.t[(size_t)y * pic.w + x]; n++; }
    now_[HOT] = pic.t[hi]; now_[COLD] = pic.t[lo]; now_[SPOT] = sum / n;
    if (!lock) { // at least 4 degrees wide, so an even surface does not show as colorful noise
        const float c = (now_[HOT] + now_[COLD]) / 2, half = max(2.f, (now_[HOT] - now_[COLD]) / 2);
        const float k = have && newFrame ? 0.25f : 1.f; // glide, so a moving hot part does not make the colors flicker
        scaleLo += (c - half - scaleLo) * k; scaleHi += (c + half - scaleHi) * k;
        updateTone(k);
    }
    const double t = now();
    if (!have || !newFrame || t - calmTime > 0.2) { calmTime = t; memcpy(calm, now_, sizeof calm); }
}
// The camera picture as it came, so it can be turned while on hold
static thermal::Frame source, better;
static void reorient() {
    pic = thermal::orient(source, cfg.turns, cfg.mirror);
    view_ = thermal::orient(better, cfg.turns, cfg.mirror);
    measure(false);
}

static void fitWindow(bool byHand = false);
static void capturePos();
static void onFrame() {
    auto f = link_.take();
    if (!f || state != LINK_OK || hold) return;
    source = std::move(f->raw);
    const bool other = source.w != cfg.camW || source.h != cfg.camH; // a camera with another resolution
    if (other) { cfg.camW = source.w; cfg.camH = source.h; }
    better = std::move(f->better);
    pic = thermal::orient(source, cfg.turns, cfg.mirror);
    view_ = thermal::orient(better, cfg.turns, cfg.mirror);
    measure(true);
    if (other) { fitWindow(); capturePos(); cfg.save(); }
    const double t = now();
    Sample s = {t, {now_[HOT], now_[SPOT], now_[COLD]}};
    samples.push_back(s);
    while (samples.size() > 2 && samples[1].t < t - SPANS[NSPANS - 1]) samples.pop_front();
    have = true;
    static double since = 0; // the title bar shows how many pictures arrive
    static int count = 0;
    count++;
    if (t - since >= 1) {
        if (since && t - since < 3) {
            wchar_t b[80];
            swprintf(b, 80, L"%ls - %.0f pictures/s", APP, count / (t - since));
            SetWindowTextW(wnd, b);
        }
        since = t; count = 0;
    }
    redraw();
}

static void savePicture() {
    RECT r;
    GetClientRect(wnd, &r);
    if (!have || r.right <= 0 || r.bottom <= 0) return;
    static Canvas c;
    const std::wstring old = std::move(toast);
    toast.clear();
    c.drawn = 0;
    c.render(r.right, r.bottom, windowView(), 2, cfg.zoom ? zoomNow : 0);
    toast = old;
    const std::wstring dir = cfg.file.substr(0, cfg.file.find_last_of(L'\\') + 1) + L"Pictures";
    CreateDirectoryW(dir.c_str(), NULL);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t n[64];
    swprintf(n, 64, L"\\Infiray %04d-%02d-%02d %02d-%02d-%02d-%03d.png", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    static const CLSID png = {0x557CF406, 0x1A04, 0x11D3, {0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E}};
    Bitmap b(r.right, r.bottom, r.right * 4, PixelFormat32bppPARGB, (BYTE*)c.frame.bits);
    showToast(b.Save((dir + n).c_str(), &png, NULL) == Ok ? L"Picture saved" : L"Picture can't be saved here");
}
static void capturePos() {
    WINDOWPLACEMENT p = {sizeof p};
    if (!GetWindowPlacement(wnd, &p)) return;
    RECT r = p.rcNormalPosition;
    cfg.x = r.left; cfg.y = r.top; cfg.w = r.right - r.left; cfg.h = r.bottom - r.top;
}
static void applyFrame() {
    const LONG frame = WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    LONG st = GetWindowLongW(wnd, GWL_STYLE);
    SetWindowLongW(wnd, GWL_STYLE, cfg.clean ? (st & ~frame) | WS_POPUP : (st & ~WS_POPUP) | frame);
    LONG ex = GetWindowLongW(wnd, GWL_EXSTYLE);
    SetWindowLongW(wnd, GWL_EXSTYLE, cfg.clean ? ex | WS_EX_LAYERED : ex & ~WS_EX_LAYERED);
    SetMenu(wnd, cfg.clean ? NULL : menu);
    SetWindowPos(wnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    redraw();
}
static void applyTopmost() {
    SetWindowPos(wnd, cfg.topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}
static bool pickColor(COLORREF& c) {
    static COLORREF custom[16];
    CHOOSECOLORW cc = {sizeof cc};
    cc.hwndOwner = wnd; cc.rgbResult = c; cc.lpCustColors = custom; cc.Flags = CC_RGBINIT | CC_FULLOPEN;
    if (!ChooseColorW(&cc)) return false;
    c = cc.rgbResult;
    return true;
}
static SIZE fitted;                       // window size that belongs to the chosen video size
static float freeArea = 0, freeGraph = 0; // free size: pixels the picture covers, and height of the graph
static int sized = 0;                     // the edge that was dragged (WMSZ_...)

static RECT workArea() {
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(wnd, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcWork;
}
static void sizeClient(int w, int h) {
    RECT o, c;
    GetWindowRect(wnd, &o);
    const RECT was = o, a = workArea();
    for (int i = 0; i < 3; i++) { // the menu may wrap to more lines, which changes the space left
        GetWindowRect(wnd, &o);
        GetClientRect(wnd, &c);
        if (c.right == w && c.bottom == h) break;
        SetWindowPos(wnd, NULL, 0, 0, o.right - o.left + w - c.right, o.bottom - o.top + h - c.bottom, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    GetWindowRect(wnd, &o);
    // A window that was fully on the screen stays there when it grows
    const int dx = was.right <= a.right && o.right > a.right ? max(a.left, o.left - (o.right - a.right)) - o.left : 0;
    const int dy = was.bottom <= a.bottom && o.bottom > a.bottom ? max(a.top, o.top - (o.bottom - a.bottom)) - o.top : 0;
    if (dx < 0 || dy < 0) SetWindowPos(wnd, NULL, o.left + min(0, dx), o.top + min(0, dy), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}
static bool arranged() { // placed at a side of the screen by Windows
    typedef BOOL (WINAPI *Fn)(HWND);
    static const Fn f = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"user32"), "IsWindowArranged");
    return f && f(wnd);
}
// Gives the window the size that leaves nothing empty around the outlines.
// Free size: keeps the size of the picture, or takes it from the window after its edges were dragged by hand.
static void fitWindow(bool byHand) {
    if (!wnd || IsIconic(wnd)) return;
    RECT o, c;
    GetWindowRect(wnd, &o);
    GetClientRect(wnd, &c);
    const RECT a = workArea();
    const int view = windowView();
    if (cfg.zoom) {
        const int zoom = cfg.zoom;
        if (IsZoomed(wnd)) { ShowWindow(wnd, SW_RESTORE); GetWindowRect(wnd, &o); GetClientRect(wnd, &c); }
        cfg.zoom = zoom;
        const int maxW = a.right - a.left - (o.right - o.left - c.right), maxH = a.bottom - a.top - (o.bottom - o.top - c.bottom);
        Fixed f = fixedLayout(view, zoomNow = (float)zoom);
        while ((f.w > maxW || f.h > maxH) && zoomNow > 0.3f) f = fixedLayout(view, zoomNow -= 0.02f);
        sizeClient(f.w, f.h);
        GetWindowRect(wnd, &o);
        fitted = {o.right - o.left, o.bottom - o.top};
        freeArea = freeGraph = 0;
        return;
    }
    if (IsZoomed(wnd) || arranged() || c.right < 1 || c.bottom < 1) return;
    const int maxW = a.right - a.left - (o.right - o.left - c.right), maxH = a.bottom - a.top - (o.bottom - o.top - c.bottom);
    float e = edgeFor(c.right, c.bottom), gap = gapFor(c.right, c.bottom);
    const Layout l = arrange(RectF(e, e, c.right - 2 * e, c.bottom - 2 * e), view, gap);
    if (l.wide) {
        if (c.bottom - l.image.Height - 2 * e > 3) sizeClient(c.right, (int)ceilf(l.image.Height + 2 * e));
        freeArea = freeGraph = 0;
        return;
    }
    if (byHand || freeArea <= 0) {
        Box b = {l.in.pic.Width, l.in.pic.Height};
        const float w = c.right - 2 * e, h = c.bottom - 2 * e, open = 1e5f;
        if (sized == WMSZ_LEFT || sized == WMSZ_RIGHT) b = largestBox(w, open); // one edge: the other direction follows
        if ((sized == WMSZ_TOP || sized == WMSZ_BOTTOM) && !cfg.graph) b = largestBox(open, h - (cfg.read ? gap : 0), cfg.read ? READ_SHARE : 0);
        freeArea = b.w * b.h;
    }
    if (cfg.graph && (byHand || freeGraph <= 0) && !(freeGraph > 0 && (sized == WMSZ_LEFT || sized == WMSZ_RIGHT))) freeGraph = l.graph.Height;
    int w = 0, h = 0;
    for (float pw = sqrtf(freeArea * picW() / picH()) + 0.5f; pw > 60; pw *= 0.98f) {
        const Box b = boxFor(pw);
        w = c.right; h = c.bottom;
        for (int i = 0; i < 4; i++) {
            e = edgeFor(w, h); gap = gapFor(w, h);
            const float top = b.H + 2 * e + (cfg.read ? floorf(b.W * READ_SHARE) + gap : 0);
            const float graph = cfg.graph ? max(min(freeGraph, max(b.W * 0.3f, maxH - top - gap)), (top + gap) * GRAPH_MIN / (1 - GRAPH_MIN) + 2) + gap : 0;
            w = (int)ceilf(b.W + 2 * e); h = (int)ceilf(top + graph);
        }
        if (w <= maxW && h <= maxH) break;
    }
    if (abs(w - c.right) > 2 || abs(h - c.bottom) > 2) sizeClient(w, h);
}

// ---------- about ----------
static const wchar_t* const LINKS[] = {L"https://www.youtube.com/@northwestrepair", L"https://northwestrepair.com"};
static HWND about = NULL; // while it is open
static INT_PTR CALLBACK aboutProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    static Bitmap* logo = NULL;
    static HFONT big = NULL, under = NULL;
    static RECT place;
    switch (m) {
        case WM_INITDIALOG: {
            about = h;
            HRSRC res = FindResourceW(NULL, L"LOGO", (LPCWSTR)RT_RCDATA);
            if (HGLOBAL data = res ? LoadResource(NULL, res) : NULL) {
                IStream* s = NULL;
                const DWORD n = SizeofResource(NULL, res);
                HGLOBAL copy = GlobalAlloc(GMEM_MOVEABLE, n);
                memcpy(GlobalLock(copy), LockResource(data), n);
                GlobalUnlock(copy);
                if (CreateStreamOnHGlobal(copy, TRUE, &s) == S_OK) {
                    Bitmap b(s);
                    logo = b.Clone(0, 0, b.GetWidth(), b.GetHeight(), PixelFormat32bppPARGB);
                    s->Release();
                }
            }
            LOGFONTW f;
            GetObjectW((HFONT)SendMessageW(h, WM_GETFONT, 0, 0), sizeof f, &f);
            f.lfUnderline = TRUE; under = CreateFontIndirectW(&f);
            f.lfUnderline = FALSE; f.lfWeight = FW_BOLD; f.lfHeight = f.lfHeight * 9 / 5; big = CreateFontIndirectW(&f);
            SendDlgItemMessageW(h, IDC_COMPANY, WM_SETFONT, (WPARAM)big, TRUE);
            RECT c, r = {0, 0, 82, 10};
            GetClientRect(h, &c);
            MapDialogRect(h, &r);
            place = {(c.right - r.right) / 2, r.bottom, (c.right + r.right) / 2, r.bottom + r.right}; // square, in the middle
            HDC dc = GetDC(h); // the links are as wide as their text
            SelectObject(dc, under);
            for (int i = 0; i < 2; i++) {
                HWND b = GetDlgItem(h, IDC_YOUTUBE + i);
                SetWindowTextW(b, LINKS[i]);
                SIZE t;
                RECT q;
                GetTextExtentPoint32W(dc, LINKS[i], (int)wcslen(LINKS[i]), &t);
                GetWindowRect(b, &q);
                MapWindowPoints(NULL, h, (POINT*)&q, 2);
                SetWindowPos(b, NULL, (c.right - t.cx - 8) / 2, q.top, t.cx + 8, t.cy + 4, SWP_NOZORDER);
            }
            SelectObject(dc, GetStockObject(SYSTEM_FONT));
            ReleaseDC(h, dc);
            SetFocus(h);
            return FALSE;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            Graphics g(BeginPaint(h, &ps));
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            g.SetPixelOffsetMode(PixelOffsetModeHalf);
            if (logo) g.DrawImage(logo, Rect(place.left, place.top, place.right - place.left, place.bottom - place.top));
            EndPaint(h, &ps);
            return TRUE;
        }
        case WM_CTLCOLORDLG: case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN:
            SetBkColor((HDC)w, RGB(255, 255, 255));
            SetTextColor((HDC)w, (HWND)l == GetDlgItem(h, IDC_VERSION) ? RGB(110, 110, 110) : RGB(20, 20, 20));
            return (INT_PTR)GetStockObject(WHITE_BRUSH);
        case WM_DRAWITEM: {
            DRAWITEMSTRUCT& d = *(DRAWITEMSTRUCT*)l;
            wchar_t t[100];
            GetWindowTextW(d.hwndItem, t, 100);
            FillRect(d.hDC, &d.rcItem, (HBRUSH)GetStockObject(WHITE_BRUSH));
            HGDIOBJ old = SelectObject(d.hDC, under);
            SetBkMode(d.hDC, TRANSPARENT);
            SetTextColor(d.hDC, d.itemState & ODS_SELECTED ? RGB(200, 0, 0) : RGB(0, 90, 190));
            DrawTextW(d.hDC, t, -1, &d.rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            if (d.itemState & ODS_FOCUS && !(d.itemState & ODS_NOFOCUSRECT)) DrawFocusRect(d.hDC, &d.rcItem);
            SelectObject(d.hDC, old);
            return TRUE;
        }
        case WM_SETCURSOR:
            if ((HWND)w != GetDlgItem(h, IDC_YOUTUBE) && (HWND)w != GetDlgItem(h, IDC_WEBSITE)) return FALSE;
            SetCursor(LoadCursor(NULL, IDC_HAND));
            SetWindowLongPtrW(h, DWLP_MSGRESULT, TRUE);
            return TRUE;
        case WM_COMMAND: {
            const int id = LOWORD(w);
            if (id == IDOK || id == IDCANCEL) EndDialog(h, 0);
            else if ((id == IDC_YOUTUBE || id == IDC_WEBSITE) && HIWORD(w) == BN_CLICKED)
                ShellExecuteW(h, L"open", LINKS[id - IDC_YOUTUBE], NULL, NULL, SW_SHOWNORMAL);
            return TRUE;
        }
        case WM_DESTROY:
            about = NULL;
            delete logo; logo = NULL;
            DeleteObject(big); DeleteObject(under);
            return TRUE;
    }
    return FALSE;
}
static void buildMenu() {
    menu = CreateMenu();
    portMenu = CreatePopupMenu();
    HMENU view = CreatePopupMenu(), picm = CreatePopupMenu(), span = CreatePopupMenu(), opt = CreatePopupMenu(), help = CreatePopupMenu();
    HMENU trans = CreatePopupMenu(), outl = CreatePopupMenu(), pal = CreatePopupMenu(), turn = CreatePopupMenu(), src = CreatePopupMenu(), zoom = CreatePopupMenu(), enh = CreatePopupMenu(), sens = CreatePopupMenu(), rng = CreatePopupMenu();
    for (int i = 0; i < 3; i++) AppendMenuW(rng, MF_STRING, ID_RANGE + i, RANGE_NAMES[i]);
    for (int i = 0; i < 4; i++) AppendMenuW(sens, MF_STRING, ID_SENSE + i, SENSE_NAMES[i]);
    for (int i = 0; i < 3; i++) AppendMenuW(enh, MF_STRING, ID_ENHANCE + i, ENHANCE_NAMES[i]);
    for (int i = 0; i < 3; i++) AppendMenuW(zoom, MF_STRING, ID_ZOOM + i, ZOOM_NAMES[i]);
    for (int i = 0; i < NSPANS; i++) AppendMenuW(span, MF_STRING, ID_SPAN + i, SPAN_NAMES[i]);
    for (int i = 0; i < 5; i++) AppendMenuW(trans, MF_STRING, ID_TRANS + i, TRANS_NAMES[i]);
    for (int i = 0; i < 3; i++) AppendMenuW(outl, MF_STRING, ID_OUTLINE + i, OUTLINE_NAMES[i]);
    for (int i = 0; i < NPALETTES; i++) AppendMenuW(pal, MF_STRING, ID_PALETTE + i, PALETTES[i].name);
    for (int i = 0; i < 4; i++) AppendMenuW(turn, MF_STRING, ID_TURN + i, TURN_NAMES[i]);
    for (int i = 0; i < NSOURCES; i++) AppendMenuW(src, MF_STRING, ID_SOURCE + i, SOURCE_NAMES[i]);

    AppendMenuW(picm, MF_POPUP, (UINT_PTR)pal, L"&Colors\tP");
    AppendMenuW(picm, MF_POPUP, (UINT_PTR)enh, L"Enha&nce picture\tE");
    AppendMenuW(picm, MF_POPUP, (UINT_PTR)sens, L"Sensiti&vity\tV");
    AppendMenuW(picm, MF_POPUP, (UINT_PTR)rng, L"Camera measuring ran&ge");
    AppendMenuW(picm, MF_STRING, ID_LOCK, L"&Lock color scale\tL");
    AppendMenuW(picm, MF_STRING, ID_HOLD, L"&Hold\tH");
    AppendMenuW(picm, MF_STRING, ID_SAVE, L"&Save picture\tS");
    AppendMenuW(picm, MF_SEPARATOR, 0, NULL);
    AppendMenuW(picm, MF_POPUP, (UINT_PTR)turn, L"&Turn\tR");
    AppendMenuW(picm, MF_STRING, ID_MIRROR, L"&Mirror\tM");
    AppendMenuW(picm, MF_STRING, ID_SMOOTH, L"Smoo&th picture");
    AppendMenuW(picm, MF_SEPARATOR, 0, NULL);
    AppendMenuW(picm, MF_STRING, ID_MARKHOT, L"Mark h&ottest point");
    AppendMenuW(picm, MF_STRING, ID_MARKSPOT, L"Mark s&pot (click the picture to move it)");
    AppendMenuW(picm, MF_STRING, ID_MARKCOLD, L"Mark col&dest point");
    AppendMenuW(picm, MF_STRING, ID_CENTER, L"Spot to c&enter");
    AppendMenuW(picm, MF_SEPARATOR, 0, NULL);
    AppendMenuW(picm, MF_STRING, ID_CALIBRATE, L"C&alibrate now\tK");

    AppendMenuW(view, MF_POPUP, (UINT_PTR)zoom, L"Window si&ze\tX");
    AppendMenuW(view, MF_SEPARATOR, 0, NULL);
    AppendMenuW(view, MF_STRING, ID_READ, L"Show &readings\tN");
    AppendMenuW(view, MF_STRING, ID_BAR, L"Show color sca&le");
    AppendMenuW(view, MF_STRING, ID_GRAPH, L"Show &graph\tG");
    AppendMenuW(view, MF_POPUP, (UINT_PTR)src, L"Graph sho&ws");
    AppendMenuW(view, MF_POPUP, (UINT_PTR)span, L"Graph time &span");
    AppendMenuW(view, MF_STRING, ID_CLEARGRAPH, L"&Clear graph\tC");
    AppendMenuW(view, MF_SEPARATOR, 0, NULL);
    AppendMenuW(view, MF_STRING, ID_CLEAN, L"&Hide title bar and menu\tF11");
    AppendMenuW(view, MF_STRING, ID_TOPMOST, L"Always on &top\tT");
    AppendMenuW(view, MF_SEPARATOR, 0, NULL);
    AppendMenuW(view, MF_POPUP, (UINT_PTR)trans, L"Background trans&parency");
    AppendMenuW(view, MF_POPUP, (UINT_PTR)outl, L"Text &outline");
    AppendMenuW(view, MF_STRING, ID_TEXTCOLOR, L"Te&xt color...");
    AppendMenuW(view, MF_STRING, ID_BACKCOLOR, L"&Background color...");
    AppendMenuW(view, MF_STRING, ID_GRAPHCOLOR, L"Gr&aph color...");
    AppendMenuW(view, MF_STRING, ID_DARK, L"&Dark colors");
    AppendMenuW(view, MF_STRING, ID_GREEN, L"Gr&een screen colors");

    AppendMenuW(opt, MF_STRING, ID_FAHRENHEIT, L"&Fahrenheit\tF");
    AppendMenuW(opt, MF_SEPARATOR, 0, NULL);
    AppendMenuW(opt, MF_STRING, ID_REMPOS, L"Remember window &position");
    AppendMenuW(opt, MF_STRING, ID_AUTOCON, L"&Auto-connect to last camera");
    AppendMenuW(opt, MF_STRING, ID_REMGRAPH, L"Remember &graph on/off");
    AppendMenuW(opt, MF_STRING, ID_AUTOCAL, L"Auto-&calibrate every 3 minutes (T2S+, T3S)");

    AppendMenuW(help, MF_STRING, ID_VERSION, L"&About Infiray Viewer " TEXT(APP_VERSION) L"...");
    AppendMenuW(help, MF_SEPARATOR, 0, NULL);
    AppendMenuW(help, MF_STRING, ID_LOG, L"Write camera-log.txt to find camera &problems");

    AppendMenuW(menu, MF_POPUP, (UINT_PTR)portMenu, L"&Connection");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)picm, L"&Picture");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)view, L"&View");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)opt, L"&Options");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)help, L"&Help");
}
static void checkMenu() {
    auto check = [](int id, bool on) { CheckMenuItem(menu, id, on ? MF_CHECKED : MF_UNCHECKED); };
    check(ID_GRAPH, cfg.graph); check(ID_READ, cfg.read); check(ID_BAR, cfg.bar); check(ID_TOPMOST, cfg.topmost); check(ID_CLEAN, cfg.clean);
    check(ID_REMPOS, cfg.rememberPos); check(ID_LOG, cameraLogOn); check(ID_AUTOCON, cfg.autoConnect); check(ID_REMGRAPH, cfg.rememberGraph);
    check(ID_FAHRENHEIT, cfg.fahrenheit); check(ID_AUTOCAL, autoCalibrate);
    check(ID_LOCK, lock); check(ID_HOLD, hold); check(ID_MIRROR, cfg.mirror); check(ID_SMOOTH, cfg.smooth);
    check(ID_MARKHOT, cfg.mark[HOT]); check(ID_MARKSPOT, cfg.mark[SPOT]); check(ID_MARKCOLD, cfg.mark[COLD]);
    auto enable = [](int id, bool on) { EnableMenuItem(menu, id, on ? MF_ENABLED : MF_GRAYED); };
    enable(ID_CALIBRATE, link_.canCalibrate()); // the P2 Pro does it on its own
    enable(ID_SAVE, have); enable(ID_HOLD, have); enable(ID_LOCK, have);
    for (int i = 0; i < 5; i++) check(ID_TRANS + i, cfg.transparency == TRANS[i]);
    for (int i = 0; i < 3; i++) check(ID_OUTLINE + i, cfg.outline == i);
    for (int i = 0; i < NSPANS; i++) check(ID_SPAN + i, cfg.span == SPANS[i]);
    for (int i = 0; i < NPALETTES; i++) check(ID_PALETTE + i, cfg.palette == i);
    for (int i = 0; i < 4; i++) check(ID_SENSE + i, cfg.sense == i);
    for (int i = 0; i < 3; i++) {
        check(ID_RANGE + i, cfg.range == i);
        EnableMenuItem(menu, ID_RANGE + i, link_.canRange() ? MF_ENABLED : MF_GRAYED);
    }
    for (int i = 0; i < 3; i++) check(ID_ENHANCE + i, cfg.enhance == i);
    for (int i = 0; i < 3; i++) check(ID_ZOOM + i, cfg.zoom == ZOOMS[i]);
    for (int i = 0; i < 4; i++) check(ID_TURN + i, cfg.turns == i);
    for (int i = 0; i < NSOURCES; i++) check(ID_SOURCE + i, cfg.source == i);
}
static void listPorts() {
    while (DeleteMenu(portMenu, 0, MF_BYPOSITION)) {}
    portIds.clear();
    const std::wstring active = link_.port();
    auto add = [&](const std::wstring& id, const std::wstring& text) {
        AppendMenuW(portMenu, MF_STRING | (id == active ? MF_CHECKED : 0), ID_PORT + portIds.size(), text.c_str());
        portIds.push_back(id);
    };
    add(AUTO_PORT, L"&Find the thermal camera");
    AppendMenuW(portMenu, MF_SEPARATOR, 0, NULL);
    { usbk::List k; if (!k.cams.empty()) add(USBK_PORT, L"Infiray USB camera  (thermal, libusbK driver)"); }
    for (auto& c : listCameras()) add(c.id, c.name + (c.known ? L"  (thermal)" : L""));
    if (portIds.size() == 1) AppendMenuW(portMenu, MF_STRING | MF_GRAYED, 0, L"No cameras connected");
    AppendMenuW(portMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(portMenu, MF_STRING | (active.empty() ? MF_GRAYED : 0), ID_DISCONNECT, L"&Disconnect");
    AppendMenuW(portMenu, MF_STRING, ID_EXIT, L"E&xit");
}
static void contextMenu(int x, int y) {
    HMENU m = CreatePopupMenu();
    static const wchar_t* const names[] = {L"&Connection", L"&Picture", L"&View", L"&Options", L"&Help"};
    for (int i = 0; i < 5; i++) AppendMenuW(m, MF_POPUP, (UINT_PTR)GetSubMenu(menu, i), names[i]);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, x, y, 0, wnd, NULL);
    for (int i = 0; i < 5; i++) RemoveMenu(m, 0, MF_BYPOSITION); // the submenus belong to the menu bar
    DestroyMenu(m);
}

static void command(int id) {
    if (id >= ID_PORT && id < ID_PORT + (int)portIds.size()) { connectTo(std::wstring(portIds[id - ID_PORT])); return; }
    if (id >= ID_TRANS && id < ID_TRANS + 5) cfg.transparency = TRANS[id - ID_TRANS];
    else if (id >= ID_OUTLINE && id < ID_OUTLINE + 3) cfg.outline = id - ID_OUTLINE;
    else if (id >= ID_SPAN && id < ID_SPAN + NSPANS) cfg.span = SPANS[id - ID_SPAN];
    else if (id >= ID_PALETTE && id < ID_PALETTE + NPALETTES) { cfg.palette = id - ID_PALETTE; buildPalette(); }
    else if (id >= ID_TURN && id < ID_TURN + 4) { cfg.turns = id - ID_TURN; reorient(); }
    else if (id >= ID_SOURCE && id < ID_SOURCE + NSOURCES) cfg.source = id - ID_SOURCE;
    else if (id >= ID_ZOOM && id < ID_ZOOM + 3) { cfg.zoom = ZOOMS[id - ID_ZOOM]; freeArea = freeGraph = 0; }
    else if (id >= ID_RANGE && id < ID_RANGE + 3) {
        if (!link_.canRange()) return;
        cameraRange = cfg.range = id - ID_RANGE;
        toast = cfg.range == RANGE_AUTO ? L"Camera range: automatic" : L"";
        SetTimer(wnd, TIMER_TOAST, 2500, NULL);
    }
    else if (id >= ID_SENSE && id < ID_SENSE + 4) {
        cfg.sense = id - ID_SENSE;
        updateTone(1);
        static const wchar_t* const names[] = {L"low", L"medium", L"high", L"very high"};
        toast = std::wstring(L"Sensitivity: ") + names[cfg.sense];
        SetTimer(wnd, TIMER_TOAST, 2500, NULL);
    }
    else if (id >= ID_ENHANCE && id < ID_ENHANCE + 3) {
        cfg.enhance = id - ID_ENHANCE;
        enhanceLevel = cfg.enhance;
        enhancer.reset();
        if (source.w && have) { better = enhancer.run(source, cfg.enhance); view_ = thermal::orient(better, cfg.turns, cfg.mirror); } // also while on hold
        toast = std::wstring(L"Enhancement: ") + ENHANCE_NAMES[cfg.enhance];
        SetTimer(wnd, TIMER_TOAST, 2500, NULL);
    }
    else switch (id) {
        case ID_GRAPH: cfg.graph = !cfg.graph; updateTimer(); break;
        case ID_READ: cfg.read = !cfg.read; break;
        case ID_BAR: cfg.bar = !cfg.bar; break;
        case ID_CLEARGRAPH: samples.clear(); break;
        case ID_HOLD: if (!have) return; hold = !hold; redraw(); return;
        case ID_LOCK: if (!have) return; lock = !lock; redraw(); return;
        case ID_SAVE: savePicture(); return;
        case ID_CALIBRATE: if (link_.canCalibrate()) { link_.calibrate(); showToast(L"Calibrating"); } return;
        case ID_AUTOCAL: autoCalibrate = !autoCalibrate; break;
        case ID_MIRROR: cfg.mirror = !cfg.mirror; reorient(); break;
        case ID_SMOOTH: cfg.smooth = !cfg.smooth; break;
        case ID_MARKHOT: cfg.mark[HOT] = !cfg.mark[HOT]; break;
        case ID_MARKSPOT: cfg.mark[SPOT] = !cfg.mark[SPOT]; break;
        case ID_MARKCOLD: cfg.mark[COLD] = !cfg.mark[COLD]; break;
        case ID_CENTER: cfg.spotX = cfg.spotY = 0.5; measure(false); break;
        case ID_FAHRENHEIT: cfg.fahrenheit = !cfg.fahrenheit; break;
        case ID_TOPMOST: cfg.topmost = !cfg.topmost; applyTopmost(); break;
        case ID_CLEAN: cfg.clean = !cfg.clean; applyFrame(); break;
        case ID_TEXTCOLOR: if (!pickColor(cfg.text)) return; break;
        case ID_BACKCOLOR: if (!pickColor(cfg.back)) return; break;
        case ID_GRAPHCOLOR: if (!pickColor(cfg.trace)) return; break;
        case ID_DARK: cfg.text = RGB(120, 255, 180); cfg.back = RGB(14, 17, 22); cfg.trace = RGB(63, 169, 245); break;
        case ID_GREEN: cfg.text = RGB(255, 255, 255); cfg.back = RGB(0, 255, 0); cfg.transparency = 0; break; // for a chroma key
        case ID_VERSION: DialogBoxParamW(GetModuleHandleW(NULL), L"ABOUT", wnd, aboutProc, 0); return;
        case ID_LOG: // connect again, so the log covers it from the start
            cameraLogOn = !cameraLogOn;
            if (cameraLogOn && !link_.port().empty()) connectTo(link_.port());
            break;
        case ID_REMPOS: cfg.rememberPos = !cfg.rememberPos; break;
        case ID_AUTOCON: cfg.autoConnect = !cfg.autoConnect; break;
        case ID_REMGRAPH: cfg.rememberGraph = !cfg.rememberGraph; break;
        case ID_DISCONNECT: link_.close(); setState(LINK_OFF); return;
        case ID_EXIT: SendMessageW(wnd, WM_CLOSE, 0, 0); return;
        default: return;
    }
    fitWindow(); // what is shown may have changed
    if (id >= ID_ZOOM && id < ID_ZOOM + 3 && cfg.zoom && zoomNow < cfg.zoom) {
        wchar_t b[80];
        swprintf(b, 80, L"Too large for this screen, shown at X%.1f", zoomNow);
        showToast(b);
    }
    capturePos();
    cfg.save();
    redraw();
}

static POINT clicked;
static void moveSpot() {
    const RectF& r = winCanvas.picture;
    if (!have || r.Width < 1 || r.Height < 1) return;
    const double x = (clicked.x - r.X) / r.Width, y = (clicked.y - r.Y) / r.Height;
    if (x < 0 || y < 0 || x >= 1 || y >= 1) return;
    const thermal::Point p = thermal::toSensor({x, y}, cfg.turns, cfg.mirror);
    cfg.spotX = p.x; cfg.spotY = p.y;
    measure(false);
    capturePos();
    cfg.save();
    redraw();
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_FRAME: if (w == link_.id()) onFrame(); return 0;
        case WM_RANGE: {
            static bool asked = false; // only a change is worth a message, not what the camera had at the start
            if (w != link_.id()) return 0;
            if (l == RANGE_SWITCHING) { asked = true; toast = L"Camera switches its range..."; KillTimer(h, TIMER_TOAST); redraw(); return 0; }
            if (l == RANGE_FAILED) { // back to what every camera starts with
                cameraRange = cfg.range = RANGE_120;
                cfg.save();
                showToast(L"The camera did not switch its range");
            }
            else if (asked) showToast(l == RANGE_HIGH ? L"Camera range up to 120 \u00B0C" : L"Camera range up to 550 \u00B0C");
            asked = false;
            return 0;
        }
        case WM_LINK:
            if (w == link_.id()) setState((LinkState)l);
            return 0;
        case WM_TIMER:
            if (w == TIMER_FRAME) showFrame();
            if (w == TIMER_CLICK) { KillTimer(h, TIMER_CLICK); moveSpot(); }
            if (w == TIMER_TOAST) { KillTimer(h, TIMER_TOAST); toast.clear(); redraw(); }
            return 0;
        case WM_PRESENT: presentPosted = false; if (cfg.clean) presentLayered(); return 0;
        case WM_RENDER: renderJob(*(RenderJob*)l); return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT r;
            GetClientRect(h, &r);
            if (!cfg.clean && r.right > 0 && r.bottom > 0) paint(dc, r.right, r.bottom);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_SIZE:
            if (w == SIZE_MAXIMIZED) cfg.zoom = 0;
            redraw();
            return 0;
        case WM_GETMINMAXINFO: ((MINMAXINFO*)l)->ptMinTrackSize = {240, 200}; return 0;
        case WM_INITMENUPOPUP:
            if ((HMENU)w == portMenu) listPorts(); // only here, asking Windows for cameras takes a moment
            else checkMenu();
            return 0;
        case WM_COMMAND: command(LOWORD(w)); return 0;
        case WM_CONTEXTMENU: {
            POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            if (l == -1) { p = {20, 20}; ClientToScreen(h, &p); }
            contextMenu(p.x, p.y);
            return 0;
        }
        case WM_KEYDOWN:
            switch (w) {
                case 'G': command(ID_GRAPH); break;
                case 'N': command(ID_READ); break;
                case 'T': command(ID_TOPMOST); break;
                case 'C': command(ID_CLEARGRAPH); break;
                case 'H': command(ID_HOLD); break;
                case 'L': command(ID_LOCK); break;
                case 'S': command(ID_SAVE); break;
                case 'K': command(ID_CALIBRATE); break;
                case 'M': command(ID_MIRROR); break;
                case 'F': command(ID_FAHRENHEIT); break;
                case 'P': command(ID_PALETTE + (cfg.palette + 1) % NPALETTES); break;
                case 'R': command(ID_TURN + ((cfg.turns + (cfg.mirror ? 3 : 1)) & 3)); break; // always clockwise as seen
                case 'E': command(ID_ENHANCE + (cfg.enhance + 1) % 3); break;
                case 'V': command(ID_SENSE + (cfg.sense + 1) % 4); break;
                case 'X': command(ID_ZOOM + (cfg.zoom == 1 ? 1 : 0)); break; // X1, X2, X1, ...
                case VK_F11: command(ID_CLEAN); break;
                case VK_ESCAPE: if (cfg.clean) command(ID_CLEAN); break;
            }
            return 0;
        case WM_LBUTTONDBLCLK: KillTimer(h, TIMER_CLICK); command(ID_CLEAN); return 0;
        case WM_LBUTTONDOWN: { // drag the window from anywhere; a click without moving places the spot
            RECT a, b;
            clicked = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            GetWindowRect(h, &a);
            ReleaseCapture();
            SendMessageW(h, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            GetWindowRect(h, &b);
            if (EqualRect(&a, &b)) SetTimer(h, TIMER_CLICK, GetDoubleClickTime(), NULL); // unless it becomes a double click
            return 0;
        }
        case WM_NCLBUTTONDBLCLK:
            if (cfg.clean) { command(ID_CLEAN); return 0; }
            break;
        case WM_NCHITTEST:
            if (cfg.clean) { // edges still resize without a frame
                RECT r;
                GetWindowRect(h, &r);
                const int e = 8, x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
                const int cx = x < r.left + e ? 0 : x >= r.right - e ? 2 : 1, cy = y < r.top + e ? 0 : y >= r.bottom - e ? 2 : 1;
                static const int hit[3][3] = {{HTTOPLEFT, HTTOP, HTTOPRIGHT}, {HTLEFT, HTCLIENT, HTRIGHT}, {HTBOTTOMLEFT, HTBOTTOM, HTBOTTOMRIGHT}};
                return hit[cy][cx];
            }
            break;
        case WM_SIZING: sized = (int)w; break;
        case WM_EXITSIZEMOVE: {
            RECT o;
            GetWindowRect(h, &o);
            if (o.right - o.left != fitted.cx || o.bottom - o.top != fitted.cy) cfg.zoom = 0; // resized by hand
            if (sized && !cfg.zoom) fitWindow(true);
            sized = 0;
            capturePos();
            cfg.save();
            redraw();
            return 0;
        }
        case WM_ENDSESSION: if (w) { capturePos(); cfg.save(); } return 0;
        case WM_CLOSE:
            if (about) { EndDialog(about, 0); PostMessageW(h, WM_CLOSE, 0, 0); return 0; }
            capturePos(); cfg.save(); DestroyWindow(h); return 0;
        case WM_DESTROY: link_.close(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR args, int show) {
    GdiplusStartupInput gi;
    ULONG_PTR tok;
    GdiplusStartup(&tok, &gi, NULL);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_FULL);
    cfg.load();
    enhanceLevel = cfg.enhance;
    cameraRange = cfg.range;
    buildPalette();
    buildMenu();

    WNDCLASSEXW wc = {sizeof wc};
    wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = L"InfirayViewer";
    RegisterClassExW(&wc);

    HDC sdc = GetDC(NULL);
    const int dpi = GetDeviceCaps(sdc, LOGPIXELSX);
    ReleaseDC(NULL, sdc);
    wnd = CreateWindowExW(0, wc.lpszClassName, APP, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                          MulDiv(600, dpi, 96), MulDiv(760, dpi, 96), NULL, menu, inst, NULL);
    if (!wnd) return 1;
    if (cfg.clean) applyFrame();
    if (cfg.w >= 240 && cfg.h >= 200) {
        WINDOWPLACEMENT p = {sizeof p};
        p.showCmd = SW_HIDE;
        p.rcNormalPosition = {cfg.x, cfg.y, cfg.x + cfg.w, cfg.y + cfg.h};
        // Ignore a saved position on a monitor that is no longer there
        if (MonitorFromRect(&p.rcNormalPosition, MONITOR_DEFAULTTONULL)) SetWindowPlacement(wnd, &p);
    }
    if (cfg.topmost) applyTopmost();
    ShowWindow(wnd, show);
    fitWindow();
    web.start(wnd, cfg.webPort);
    redraw();
    if (!wcsncmp(args, FILE_PORT, wcslen(FILE_PORT))) cfg.port = args; // recorded frames instead of a camera
    if (cfg.autoConnect || !cfg.port.compare(0, wcslen(FILE_PORT), FILE_PORT)) connectTo(cfg.port);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    MFShutdown();
    GdiplusShutdown(tok);
    return 0;
}
