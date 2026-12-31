// A stand-in for mf.dll that offers a simulated P2 Pro as a Media Foundation camera, for running the viewer in Wine.
// Frames come from the raw file in FAKECAM_FILE. FAKECAM_MODE: ok, busy, blocked, none, unplug (stops after 3 s).
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <deque>
static std::string env(const char* n) { char b[512] = ""; GetEnvironmentVariableA(n, b, 512); return b; }
template <class I> struct Ref : I {
    std::atomic<ULONG> n{1};
    virtual ~Ref() {}
    STDMETHODIMP_(ULONG) AddRef() override { return ++n; }
    STDMETHODIMP_(ULONG) Release() override { ULONG k = --n; if (!k) delete this; return k; }
};
struct Source;
#define EVENTS(q) \
    STDMETHODIMP GetEvent(DWORD f, IMFMediaEvent** e) override { return q->GetEvent(f, e); } \
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* c, IUnknown* s) override { return q->BeginGetEvent(c, s); } \
    STDMETHODIMP EndGetEvent(IMFAsyncResult* r, IMFMediaEvent** e) override { return q->EndGetEvent(r, e); } \
    STDMETHODIMP QueueEvent(MediaEventType t, REFGUID g, HRESULT h, const PROPVARIANT* v) override { return q->QueueEventParamVar(t, g, h, v); }
struct Stream : Ref<IMFMediaStream> {
    IMFMediaSource* src; IMFStreamDescriptor* sd; IMFMediaEventQueue* q; HANDLE thread = NULL, quit;
    std::mutex m; std::deque<IUnknown*> want;
    Stream(IMFMediaSource* s, IMFStreamDescriptor* d) : src(s), sd(d) { MFCreateEventQueue(&q); quit = CreateEventW(0, 1, 0, 0); }
    STDMETHODIMP QueryInterface(REFIID i, void** o) override {
        if (i == IID_IUnknown || i == __uuidof(IMFMediaEventGenerator) || i == __uuidof(IMFMediaStream)) { AddRef(); *o = this; return S_OK; }
        *o = NULL; return E_NOINTERFACE;
    }
    EVENTS(q)
    STDMETHODIMP GetMediaSource(IMFMediaSource** s) override { src->AddRef(); *s = src; return S_OK; }
    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** d) override { sd->AddRef(); *d = sd; return S_OK; }
    STDMETHODIMP RequestSample(IUnknown* t) override { std::lock_guard<std::mutex> l(m); if (t) t->AddRef(); want.push_back(t); return S_OK; }
    void run() {
        const DWORD size = 256 * 384 * 2;
        HANDLE f = CreateFileA(env("FAKECAM_FILE").c_str(), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
        const DWORD start = GetTickCount();
        const bool unplug = env("FAKECAM_MODE") == "unplug";
        while (WaitForSingleObject(quit, 40) == WAIT_TIMEOUT) {
            if (unplug && GetTickCount() - start > 3000) { q->QueueEventParamVar(MEError, GUID_NULL, MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED, NULL); break; }
            IUnknown* t;
            { std::lock_guard<std::mutex> l(m); if (want.empty()) continue; t = want.front(); want.pop_front(); }
            IMFMediaBuffer* b; IMFSample* s; BYTE* p; DWORD n = 0;
            MFCreateMemoryBuffer(size, &b); b->Lock(&p, 0, 0);
            ReadFile(f, p, size, &n, 0);
            if (n < size) { SetFilePointer(f, 0, 0, FILE_BEGIN); ReadFile(f, p, size, &n, 0); }
            b->Unlock(); b->SetCurrentLength(size);
            MFCreateSample(&s); s->AddBuffer(b); b->Release();
            s->SetSampleTime((LONGLONG)(GetTickCount() - start) * 10000);
            if (t) { s->SetUnknown(MFSampleExtension_Token, t); t->Release(); }
            q->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, s); s->Release();
        }
        CloseHandle(f);
    }
    static DWORD WINAPI main(LPVOID a) { ((Stream*)a)->run(); return 0; }
};
struct Source : Ref<IMFMediaSource> {
    IMFMediaEventQueue* q; IMFPresentationDescriptor* pd; Stream* st; bool started = false;
    Source() {
        MFCreateEventQueue(&q);
        std::vector<IMFMediaType*> ts;
        for (int h : {192, 384}) { // the plain picture comes first, as on the real camera
            IMFMediaType* t; MFCreateMediaType(&t);
            t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video); t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_YUY2);
            MFSetAttributeSize(t, MF_MT_FRAME_SIZE, 256, h); MFSetAttributeRatio(t, MF_MT_FRAME_RATE, 25, 1);
            ts.push_back(t);
        }
        IMFStreamDescriptor* sd; MFCreateStreamDescriptor(0, (DWORD)ts.size(), ts.data(), &sd);
        IMFMediaTypeHandler* h; sd->GetMediaTypeHandler(&h); h->SetCurrentMediaType(ts[0]); h->Release();
        MFCreatePresentationDescriptor(1, &sd, &pd); pd->SelectStream(0);
        st = new Stream(this, sd);
    }
    STDMETHODIMP QueryInterface(REFIID i, void** o) override {
        if (i == IID_IUnknown || i == __uuidof(IMFMediaEventGenerator) || i == __uuidof(IMFMediaSource)) { AddRef(); *o = this; return S_OK; }
        *o = NULL; return E_NOINTERFACE;
    }
    EVENTS(q)
    STDMETHODIMP GetCharacteristics(DWORD* c) override { *c = MFMEDIASOURCE_IS_LIVE; return S_OK; }
    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** p) override { return pd->Clone(p); }
    STDMETHODIMP Start(IMFPresentationDescriptor*, const GUID*, const PROPVARIANT* v) override {
        q->QueueEventParamUnk(started ? MEUpdatedStream : MENewStream, GUID_NULL, S_OK, static_cast<IMFMediaStream*>(st));
        q->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, v);
        st->QueueEvent(MEStreamStarted, GUID_NULL, S_OK, v);
        if (!started) st->thread = CreateThread(0, 0, Stream::main, st, 0, 0);
        started = true;
        return S_OK;
    }
    STDMETHODIMP Stop() override { return S_OK; }
    STDMETHODIMP Pause() override { return S_OK; }
    STDMETHODIMP Shutdown() override {
        SetEvent(st->quit);
        if (st->thread) WaitForSingleObject(st->thread, 2000);
        st->q->Shutdown(); q->Shutdown();
        OutputDebugStringA("fakecam: released"); 
        HANDLE f = CreateFileA("C:\\fakecam-released", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0); CloseHandle(f);
        return S_OK;
    }
};
// The activation object keeps its texts in a normal attribute store
struct Activate : Ref<IMFActivate> {
    IMFAttributes* a;
    Activate() {
        MFCreateAttributes(&a, 4);
        a->SetString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, L"USB Camera");
        a->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, L"\\\\?\\usb#vid_0bda&pid_5830&mi_00#simulated#{e5323777-f976-4f5b-9b55-b94699c46e44}\\global");
    }
    STDMETHODIMP QueryInterface(REFIID i, void** o) override {
        if (i == IID_IUnknown || i == __uuidof(IMFAttributes) || i == __uuidof(IMFActivate)) { AddRef(); *o = this; return S_OK; }
        *o = NULL; return E_NOINTERFACE;
    }
    STDMETHODIMP ActivateObject(REFIID, void** o) override {
        const std::string m = env("FAKECAM_MODE");
        *o = NULL;
        if (m == "blocked") return E_ACCESSDENIED;
        if (m == "busy") return (HRESULT)0xC00D3704;
        *o = static_cast<IMFMediaSource*>(new Source);
        return S_OK;
    }
    STDMETHODIMP ShutdownObject() override { return S_OK; }
    STDMETHODIMP DetachObject() override { return S_OK; }
    STDMETHODIMP GetItem(REFGUID k, PROPVARIANT* v) override { return a->GetItem(k, v); }
    STDMETHODIMP GetItemType(REFGUID k, MF_ATTRIBUTE_TYPE* t) override { return a->GetItemType(k, t); }
    STDMETHODIMP CompareItem(REFGUID k, REFPROPVARIANT v, BOOL* b) override { return a->CompareItem(k, v, b); }
    STDMETHODIMP Compare(IMFAttributes* o, MF_ATTRIBUTES_MATCH_TYPE t, BOOL* b) override { return a->Compare(o, t, b); }
    STDMETHODIMP GetUINT32(REFGUID k, UINT32* v) override { return a->GetUINT32(k, v); }
    STDMETHODIMP GetUINT64(REFGUID k, UINT64* v) override { return a->GetUINT64(k, v); }
    STDMETHODIMP GetDouble(REFGUID k, double* v) override { return a->GetDouble(k, v); }
    STDMETHODIMP GetGUID(REFGUID k, GUID* v) override { return a->GetGUID(k, v); }
    STDMETHODIMP GetStringLength(REFGUID k, UINT32* v) override { return a->GetStringLength(k, v); }
    STDMETHODIMP GetString(REFGUID k, LPWSTR s, UINT32 n, UINT32* l) override { return a->GetString(k, s, n, l); }
    STDMETHODIMP GetAllocatedString(REFGUID k, LPWSTR* s, UINT32* l) override { return a->GetAllocatedString(k, s, l); }
    STDMETHODIMP GetBlobSize(REFGUID k, UINT32* l) override { return a->GetBlobSize(k, l); }
    STDMETHODIMP GetBlob(REFGUID k, UINT8* b, UINT32 n, UINT32* l) override { return a->GetBlob(k, b, n, l); }
    STDMETHODIMP GetAllocatedBlob(REFGUID k, UINT8** b, UINT32* l) override { return a->GetAllocatedBlob(k, b, l); }
    STDMETHODIMP GetUnknown(REFGUID k, REFIID i, LPVOID* o) override { return a->GetUnknown(k, i, o); }
    STDMETHODIMP SetItem(REFGUID k, REFPROPVARIANT v) override { return a->SetItem(k, v); }
    STDMETHODIMP DeleteItem(REFGUID k) override { return a->DeleteItem(k); }
    STDMETHODIMP DeleteAllItems() override { return a->DeleteAllItems(); }
    STDMETHODIMP SetUINT32(REFGUID k, UINT32 v) override { return a->SetUINT32(k, v); }
    STDMETHODIMP SetUINT64(REFGUID k, UINT64 v) override { return a->SetUINT64(k, v); }
    STDMETHODIMP SetDouble(REFGUID k, double v) override { return a->SetDouble(k, v); }
    STDMETHODIMP SetGUID(REFGUID k, REFGUID v) override { return a->SetGUID(k, v); }
    STDMETHODIMP SetString(REFGUID k, LPCWSTR v) override { return a->SetString(k, v); }
    STDMETHODIMP SetBlob(REFGUID k, const UINT8* b, UINT32 n) override { return a->SetBlob(k, b, n); }
    STDMETHODIMP SetUnknown(REFGUID k, IUnknown* u) override { return a->SetUnknown(k, u); }
    STDMETHODIMP LockStore() override { return a->LockStore(); }
    STDMETHODIMP UnlockStore() override { return a->UnlockStore(); }
    STDMETHODIMP GetCount(UINT32* n) override { return a->GetCount(n); }
    STDMETHODIMP GetItemByIndex(UINT32 i, GUID* k, PROPVARIANT* v) override { return a->GetItemByIndex(i, k, v); }
    STDMETHODIMP CopyAllItems(IMFAttributes* o) override { return a->CopyAllItems(o); }
};
extern "C" __declspec(dllexport) HRESULT WINAPI MFEnumDeviceSources(IMFAttributes*, IMFActivate*** l, UINT32* n) {
    *l = (IMFActivate**)CoTaskMemAlloc(sizeof(void*));
    *n = env("FAKECAM_MODE") == "none" ? 0 : 1;
    if (*n) (*l)[0] = new Activate;
    return S_OK;
}
