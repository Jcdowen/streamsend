// StreamSend - a dependency-free VST3 effect for Windows.
// Passes audio straight through (so your ASIO monitoring is untouched) and
// also sends a copy to any Windows (WASAPI shared-mode) output device, e.g.
// "CABLE Input (VB-Audio Virtual Cable)", so Discord can pick it up.
//
// Written without the Steinberg SDK or Windows SDK headers: the needed VST3 and
// WASAPI COM interfaces are declared by hand below (MSVC x64 ABI).

#include <stdint.h>
#include <stddef.h>

// ---------------------------------------------------------------------------
// Minimal runtime (no CRT)
// ---------------------------------------------------------------------------
extern "C" {
int _fltused = 0;
void* memset(void* d, int c, size_t n) { volatile uint8_t* p = (volatile uint8_t*)d; while (n--) *p++ = (uint8_t)c; return d; }
void* memcpy(void* d, const void* s, size_t n) { volatile uint8_t* a = (volatile uint8_t*)d; const uint8_t* b = (const uint8_t*)s; while (n--) *a++ = *b++; return d; }
void* memmove(void* d, const void* s, size_t n) {
    volatile uint8_t* a = (volatile uint8_t*)d; const uint8_t* b = (const uint8_t*)s;
    if (a < b) { while (n--) *a++ = *b++; } else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
int memcmp(const void* x, const void* y, size_t n) {
    const uint8_t* a = (const uint8_t*)x; const uint8_t* b = (const uint8_t*)y;
    for (; n; --n, ++a, ++b) if (*a != *b) return *a < *b ? -1 : 1;
    return 0;
}
int _purecall() { return 0; }
}

typedef void* HANDLE;
typedef int32_t HRESULT;
typedef uint32_t DWORD;
struct GUID { uint32_t Data1; uint16_t Data2; uint16_t Data3; uint8_t Data4[8]; };

extern "C" {
__declspec(dllimport) HANDLE CreateThread(void*, size_t, DWORD (*)(void*), void*, DWORD, DWORD*);
__declspec(dllimport) HANDLE CreateEventW(void*, int, int, const wchar_t*);
__declspec(dllimport) int SetEvent(HANDLE);
__declspec(dllimport) DWORD WaitForSingleObject(HANDLE, DWORD);
__declspec(dllimport) int CloseHandle(HANDLE);
__declspec(dllimport) void Sleep(DWORD);
__declspec(dllimport) HANDLE GetProcessHeap();
__declspec(dllimport) void* HeapAlloc(HANDLE, DWORD, size_t);
__declspec(dllimport) int HeapFree(HANDLE, DWORD, void*);
__declspec(dllimport) int SetThreadPriority(HANDLE, int);
__declspec(dllimport) HANDLE GetCurrentThread();
__declspec(dllimport) void OutputDebugStringW(const wchar_t*);
__declspec(dllimport) uint64_t GetTickCount64();
__declspec(dllimport) HRESULT CoInitializeEx(void*, DWORD);
__declspec(dllimport) void CoUninitialize();
__declspec(dllimport) HRESULT CoCreateInstance(const GUID&, void*, DWORD, const GUID&, void**);
__declspec(dllimport) void CoTaskMemFree(void*);
__declspec(dllimport) HRESULT PropVariantClear(void*);
}

void* operator new(size_t n) { return HeapAlloc(GetProcessHeap(), 8 /*HEAP_ZERO_MEMORY*/, n); }
void operator delete(void* p) noexcept { if (p) HeapFree(GetProcessHeap(), 0, p); }
void operator delete(void* p, size_t) noexcept { if (p) HeapFree(GetProcessHeap(), 0, p); }

template <class T> static inline T mn(T a, T b) { return a < b ? a : b; }
template <class T> static inline T mx(T a, T b) { return a > b ? a : b; }

static void wcopy(wchar_t* dst, const wchar_t* src, int cap) { int i = 0; if (src) for (; i < cap - 1 && src[i]; ++i) dst[i] = src[i]; dst[i] = 0; }
static void acopyw(wchar_t* dst, const char* src, int cap) { int i = 0; for (; i < cap - 1 && src[i]; ++i) dst[i] = (wchar_t)(uint8_t)src[i]; dst[i] = 0; }
static void acopy(char* dst, const char* src, int cap) { int i = 0; for (; i < cap - 1 && src[i]; ++i) dst[i] = src[i]; dst[i] = 0; }
static bool wequal(const wchar_t* a, const wchar_t* b) { while (*a && *a == *b) { ++a; ++b; } return *a == *b; }
static wchar_t lw(wchar_t c) { return (c >= 'A' && c <= 'Z') ? (wchar_t)(c + 32) : c; }
static bool wcontains_ci(const wchar_t* hay, const char* needle) {
    for (; *hay; ++hay) {
        int i = 0;
        while (needle[i] && hay[i] && lw(hay[i]) == lw((wchar_t)needle[i])) ++i;
        if (!needle[i]) return true;
    }
    return false;
}

// ln(x) for display only.
static double ln(double x) {
    if (x <= 0) return -1e300;
    union { double d; uint64_t u; } v; v.d = x;
    int e = (int)((v.u >> 52) & 0x7FF) - 1023;
    v.u = (v.u & 0x000FFFFFFFFFFFFFull) | 0x3FF0000000000000ull; // mantissa in [1,2)
    double m = v.d;
    if (m > 1.41421356) { m *= 0.5; ++e; }
    double t = (m - 1) / (m + 1), t2 = t * t, s = 0, p = t;
    for (int k = 1; k < 30; k += 2) { s += p / k; p *= t2; }
    return 2 * s + e * 0.69314718055994531;
}

// Append a number with one decimal place.
static int fmt1(wchar_t* out, double v) {
    int n = 0;
    if (v < 0) { out[n++] = '-'; v = -v; }
    int64_t t = (int64_t)(v * 10 + 0.5);
    int64_t ip = t / 10; int fr = (int)(t % 10);
    wchar_t tmp[24]; int k = 0;
    do { tmp[k++] = (wchar_t)('0' + ip % 10); ip /= 10; } while (ip);
    while (k) out[n++] = tmp[--k];
    out[n++] = '.'; out[n++] = (wchar_t)('0' + fr); out[n] = 0;
    return n;
}

// ---------------------------------------------------------------------------
// VST3 interfaces (subset). IIDs use COM byte layout, which is what the
// VST3 SDK uses on Windows (COM_COMPATIBLE).
// ---------------------------------------------------------------------------
typedef int32_t tresult;
typedef uint8_t TBool;
typedef double ParamValue;
typedef uint32_t ParamID;
typedef wchar_t String128[128];
typedef char TUID[16];
typedef const char* FIDString;
typedef uint64_t SpeakerArrangement;

enum : tresult {
    kResultOk = 0, kResultFalse = 1,
    kInvalidArgument = (tresult)0x80070057, kNotImplemented = (tresult)0x80004001,
    kNoInterface = (tresult)0x80004002,
};

#define VST_UID(name, l1, l2, l3, l4) static const GUID name = { (uint32_t)(l1), (uint16_t)((uint32_t)(l2) >> 16), (uint16_t)((uint32_t)(l2) & 0xFFFF), \
    { (uint8_t)((uint32_t)(l3) >> 24), (uint8_t)((uint32_t)(l3) >> 16), (uint8_t)((uint32_t)(l3) >> 8), (uint8_t)(l3), \
      (uint8_t)((uint32_t)(l4) >> 24), (uint8_t)((uint32_t)(l4) >> 16), (uint8_t)((uint32_t)(l4) >> 8), (uint8_t)(l4) } }

VST_UID(IID_FUnknown,        0x00000000, 0x00000000, 0xC0000000, 0x00000046);
VST_UID(IID_IPluginFactory,  0x7A4D811C, 0x52114A1F, 0xAED9D2EE, 0x0B43BF9F);
VST_UID(IID_IPluginFactory2, 0x0007B650, 0xF24B4C0B, 0xA464EDB9, 0xF00B2ABB);
VST_UID(IID_IPluginBase,     0x22888DDB, 0x156E45AE, 0x8358B348, 0x08190625);
VST_UID(IID_IComponent,      0xE831FF31, 0xF2D54301, 0x928EBBEE, 0x25697802);
VST_UID(IID_IAudioProcessor, 0x42043F99, 0xB7DA453C, 0xA569E79D, 0x9AAEC33D);
VST_UID(IID_IEditController, 0xDCD7BBE3, 0x7742448D, 0xA874AACC, 0x979C759E);

// Our plugin's class ID (random).
VST_UID(CID_StreamSend,      0x5D3A9C41, 0x7E2B4F60, 0xA1C8D93E, 0x4B6F2710);

static inline bool iidEq(const void* a, const GUID& b) { return memcmp(a, &b, 16) == 0; }

class FUnknown {
public:
    virtual tresult queryInterface(const TUID iid, void** obj) = 0;
    virtual uint32_t addRef() = 0;
    virtual uint32_t release() = 0;
};

class IBStream : public FUnknown {
public:
    virtual tresult read(void* buffer, int32_t numBytes, int32_t* numBytesRead) = 0;
    virtual tresult write(void* buffer, int32_t numBytes, int32_t* numBytesWritten) = 0;
    virtual tresult seek(int64_t pos, int32_t mode, int64_t* result) = 0;
    virtual tresult tell(int64_t* pos) = 0;
};

class IPluginBase : public FUnknown {
public:
    virtual tresult initialize(FUnknown* context) = 0;
    virtual tresult terminate() = 0;
};

struct BusInfo {
    int32_t mediaType; int32_t direction; int32_t channelCount;
    String128 name; int32_t busType; uint32_t flags;
};
struct RoutingInfo { int32_t mediaType; int32_t busIndex; int32_t channel; };

class IComponent : public IPluginBase {
public:
    virtual tresult getControllerClassId(TUID classId) = 0;
    virtual tresult setIoMode(int32_t mode) = 0;
    virtual int32_t getBusCount(int32_t type, int32_t dir) = 0;
    virtual tresult getBusInfo(int32_t type, int32_t dir, int32_t index, BusInfo& bus) = 0;
    virtual tresult getRoutingInfo(RoutingInfo& inInfo, RoutingInfo& outInfo) = 0;
    virtual tresult activateBus(int32_t type, int32_t dir, int32_t index, TBool state) = 0;
    virtual tresult setActive(TBool state) = 0;
    virtual tresult setState(IBStream* state) = 0;
    virtual tresult getState(IBStream* state) = 0;
};

struct ProcessSetup { int32_t processMode; int32_t symbolicSampleSize; int32_t maxSamplesPerBlock; double sampleRate; };
struct AudioBusBuffers { int32_t numChannels; uint64_t silenceFlags; union { float** channelBuffers32; double** channelBuffers64; }; };

class IParamValueQueue : public FUnknown {
public:
    virtual ParamID getParameterId() = 0;
    virtual int32_t getPointCount() = 0;
    virtual tresult getPoint(int32_t index, int32_t& sampleOffset, ParamValue& value) = 0;
    virtual tresult addPoint(int32_t sampleOffset, ParamValue value, int32_t& index) = 0;
};
class IParameterChanges : public FUnknown {
public:
    virtual int32_t getParameterCount() = 0;
    virtual IParamValueQueue* getParameterData(int32_t index) = 0;
    virtual IParamValueQueue* addParameterData(const ParamID& id, int32_t& index) = 0;
};

struct ProcessData {
    int32_t processMode; int32_t symbolicSampleSize; int32_t numSamples;
    int32_t numInputs; int32_t numOutputs;
    AudioBusBuffers* inputs; AudioBusBuffers* outputs;
    IParameterChanges* inputParameterChanges; IParameterChanges* outputParameterChanges;
    void* inputEvents; void* outputEvents; void* processContext;
};

class IAudioProcessor : public FUnknown {
public:
    virtual tresult setBusArrangements(SpeakerArrangement* inputs, int32_t numIns, SpeakerArrangement* outputs, int32_t numOuts) = 0;
    virtual tresult getBusArrangement(int32_t dir, int32_t index, SpeakerArrangement& arr) = 0;
    virtual tresult canProcessSampleSize(int32_t symbolicSampleSize) = 0;
    virtual uint32_t getLatencySamples() = 0;
    virtual tresult setupProcessing(ProcessSetup& setup) = 0;
    virtual tresult setProcessing(TBool state) = 0;
    virtual tresult process(ProcessData& data) = 0;
    virtual uint32_t getTailSamples() = 0;
};

struct ParameterInfo {
    ParamID id; String128 title; String128 shortTitle; String128 units;
    int32_t stepCount; ParamValue defaultNormalizedValue; int32_t unitId; int32_t flags;
};

class IEditController : public IPluginBase {
public:
    virtual tresult setComponentState(IBStream* state) = 0;
    virtual tresult setState(IBStream* state) = 0;
    virtual tresult getState(IBStream* state) = 0;
    virtual int32_t getParameterCount() = 0;
    virtual tresult getParameterInfo(int32_t paramIndex, ParameterInfo& info) = 0;
    virtual tresult getParamStringByValue(ParamID id, ParamValue valueNormalized, String128 string) = 0;
    virtual tresult getParamValueByString(ParamID id, wchar_t* string, ParamValue& valueNormalized) = 0;
    virtual ParamValue normalizedParamToPlain(ParamID id, ParamValue valueNormalized) = 0;
    virtual ParamValue plainParamToNormalized(ParamID id, ParamValue plainValue) = 0;
    virtual ParamValue getParamNormalized(ParamID id) = 0;
    virtual tresult setParamNormalized(ParamID id, ParamValue value) = 0;
    virtual tresult setComponentHandler(FUnknown* handler) = 0;
    virtual void* createView(FIDString name) = 0;
};

struct PFactoryInfo { char vendor[64]; char url[256]; char email[128]; int32_t flags; };
struct PClassInfo { TUID cid; int32_t cardinality; char category[32]; char name[64]; };
struct PClassInfo2 {
    TUID cid; int32_t cardinality; char category[32]; char name[64];
    uint32_t classFlags; char subCategories[128]; char vendor[64]; char version[64]; char sdkVersion[64];
};

class IPluginFactory : public FUnknown {
public:
    virtual tresult getFactoryInfo(PFactoryInfo* info) = 0;
    virtual int32_t countClasses() = 0;
    virtual tresult getClassInfo(int32_t index, PClassInfo* info) = 0;
    virtual tresult createInstance(FIDString cid, FIDString iid, void** obj) = 0;
};
class IPluginFactory2 : public IPluginFactory {
public:
    virtual tresult getClassInfo2(int32_t index, PClassInfo2* info) = 0;
};

// ---------------------------------------------------------------------------
// WASAPI interfaces (subset)
// ---------------------------------------------------------------------------
static const GUID CLSID_MMDeviceEnumerator = { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };
static const GUID IID_IMMDeviceEnumerator  = { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };
static const GUID IID_IAudioClient         = { 0x1CB9AD4C, 0xDBFA, 0x4C32, { 0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2 } };
static const GUID IID_IAudioRenderClient   = { 0xF294ACFC, 0x3146, 0x4483, { 0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2 } };
static const GUID KSDATAFORMAT_SUBTYPE_IEEE_FLOAT = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
struct PROPERTYKEY { GUID fmtid; DWORD pid; };
static const PROPERTYKEY PKEY_Device_FriendlyName = { { 0xA45C254E, 0xDF1C, 0x4EFD, { 0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0 } }, 14 };

struct PROPVARIANT { uint16_t vt; uint16_t r1, r2, r3; union { wchar_t* pwszVal; uint64_t pad[2]; }; };

#pragma pack(push, 1)
struct WAVEFORMATEX { uint16_t wFormatTag; uint16_t nChannels; uint32_t nSamplesPerSec; uint32_t nAvgBytesPerSec; uint16_t nBlockAlign; uint16_t wBitsPerSample; uint16_t cbSize; };
struct WAVEFORMATEXTENSIBLE { WAVEFORMATEX Format; uint16_t wValidBitsPerSample; uint32_t dwChannelMask; GUID SubFormat; };
#pragma pack(pop)

class IUnknownW {
public:
    virtual HRESULT QueryInterface(const GUID& iid, void** obj) = 0;
    virtual uint32_t AddRef() = 0;
    virtual uint32_t Release() = 0;
};
class IPropertyStore : public IUnknownW {
public:
    virtual HRESULT GetCount(DWORD*) = 0;
    virtual HRESULT GetAt(DWORD, PROPERTYKEY*) = 0;
    virtual HRESULT GetValue(const PROPERTYKEY& key, PROPVARIANT* pv) = 0;
    virtual HRESULT SetValue(const PROPERTYKEY&, const PROPVARIANT&) = 0;
    virtual HRESULT Commit() = 0;
};
class IMMDevice : public IUnknownW {
public:
    virtual HRESULT Activate(const GUID& iid, DWORD ctx, PROPVARIANT* params, void** out) = 0;
    virtual HRESULT OpenPropertyStore(DWORD access, IPropertyStore** ps) = 0;
    virtual HRESULT GetId(wchar_t** id) = 0;
    virtual HRESULT GetState(DWORD* state) = 0;
};
class IMMDeviceCollection : public IUnknownW {
public:
    virtual HRESULT GetCount(uint32_t* n) = 0;
    virtual HRESULT Item(uint32_t i, IMMDevice** d) = 0;
};
class IMMDeviceEnumerator : public IUnknownW {
public:
    virtual HRESULT EnumAudioEndpoints(int flow, DWORD stateMask, IMMDeviceCollection** c) = 0;
    virtual HRESULT GetDefaultAudioEndpoint(int flow, int role, IMMDevice** d) = 0;
    virtual HRESULT GetDevice(const wchar_t* id, IMMDevice** d) = 0;
    virtual HRESULT RegisterEndpointNotificationCallback(void*) = 0;
    virtual HRESULT UnregisterEndpointNotificationCallback(void*) = 0;
};
class IAudioClient : public IUnknownW {
public:
    virtual HRESULT Initialize(int shareMode, DWORD flags, int64_t bufferDuration, int64_t periodicity, const WAVEFORMATEX* fmt, const GUID* session) = 0;
    virtual HRESULT GetBufferSize(uint32_t* frames) = 0;
    virtual HRESULT GetStreamLatency(int64_t*) = 0;
    virtual HRESULT GetCurrentPadding(uint32_t* frames) = 0;
    virtual HRESULT IsFormatSupported(int, const WAVEFORMATEX*, WAVEFORMATEX**) = 0;
    virtual HRESULT GetMixFormat(WAVEFORMATEX**) = 0;
    virtual HRESULT GetDevicePeriod(int64_t*, int64_t*) = 0;
    virtual HRESULT Start() = 0;
    virtual HRESULT Stop() = 0;
    virtual HRESULT Reset() = 0;
    virtual HRESULT SetEventHandle(HANDLE) = 0;
    virtual HRESULT GetService(const GUID& iid, void** out) = 0;
};
class IAudioRenderClient : public IUnknownW {
public:
    virtual HRESULT GetBuffer(uint32_t frames, uint8_t** data) = 0;
    virtual HRESULT ReleaseBuffer(uint32_t frames, DWORD flags) = 0;
};

#define CLSCTX_ALL 0x17
#define AUDCLNT_STREAMFLAGS_EVENTCALLBACK 0x00040000
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#define FAILED(hr) ((hr) < 0)

// ---------------------------------------------------------------------------
// The plugin
// ---------------------------------------------------------------------------
enum { kParamDevice = 0, kParamLevel, kParamMonitor, kParamSend, kParamStatus, kNumParams };
enum { kStatusIdle = 0, kStatusStarting, kStatusSending, kStatusNoDevice, kStatusError, kNumStatus };
static const char* const kStatusNames[kNumStatus] = { "Idle (not playing)", "Starting...", "Sending", "Device not found", "Device error - retrying" };
static const int kMaxDevices = 48;
static const uint32_t kRingFrames = 1u << 16; // ~1.3 s at 48 kHz
static const SpeakerArrangement kStereo = 0x3, kMono = 1ull << 19;

struct DeviceEntry { wchar_t name[128]; wchar_t id[256]; };

struct SavedState {
    uint32_t magic; uint32_t version;
    double level; int32_t monitor; int32_t send;
    wchar_t deviceName[128];
};
static const uint32_t kMagic = 0x444E5353; // "SSND"

class StreamSend final : public IComponent, public IAudioProcessor, public IEditController {
public:
    StreamSend() {
        refCount = 1;
        level = 0.70710678118654752; // gain = 2*v^2 -> 1.0 (0 dB)
        monitor = 1; send = 1; deviceIndex = 0;
        sampleRate = 48000; arrangement = kStereo; numCh = 2;
        lastGain = 1.0f;
        ring = (float*)operator new(sizeof(float) * 2 * kRingFrames);
        // entries 0 and 1 are fixed
        acopyw(devices[0].name, "Auto: VB-CABLE if installed, else default", 128);
        acopyw(devices[1].name, "Windows default output", 128);
        numDevices = 2;
    }
    void destroy() {
        stopWorker();
        operator delete(ring);
        delete this;
    }

    // ---- FUnknown (shared by all three interfaces)
    tresult queryInterface(const TUID iid, void** obj) override {
        if (!obj) return kInvalidArgument;
        if (iidEq(iid, IID_FUnknown) || iidEq(iid, IID_IPluginBase) || iidEq(iid, IID_IComponent)) *obj = static_cast<IComponent*>(this);
        else if (iidEq(iid, IID_IAudioProcessor)) *obj = static_cast<IAudioProcessor*>(this);
        else if (iidEq(iid, IID_IEditController)) *obj = static_cast<IEditController*>(this);
        else { *obj = nullptr; return kNoInterface; }
        addRef();
        return kResultOk;
    }
    uint32_t addRef() override { return (uint32_t)__atomic_add_fetch(&refCount, 1, __ATOMIC_SEQ_CST); }
    uint32_t release() override {
        int32_t r = __atomic_sub_fetch(&refCount, 1, __ATOMIC_SEQ_CST);
        if (r == 0) { destroy(); return 0; }
        return (uint32_t)r;
    }

    // ---- IPluginBase
    tresult initialize(FUnknown*) override {
        if (initCount++ > 0) return kResultOk;
        startWorker();
        return kResultOk;
    }
    tresult terminate() override {
        if (initCount > 0 && --initCount == 0) stopWorker();
        return kResultOk;
    }

    // ---- IComponent
    tresult getControllerClassId(TUID) override { return kResultFalse; } // single-component effect
    tresult setIoMode(int32_t) override { return kResultOk; }
    int32_t getBusCount(int32_t type, int32_t) override { return type == 0 ? 1 : 0; }
    tresult getBusInfo(int32_t type, int32_t dir, int32_t index, BusInfo& bus) override {
        if (type != 0 || index != 0) return kInvalidArgument;
        bus.mediaType = 0; bus.direction = dir; bus.channelCount = numCh;
        acopyw(bus.name, dir == 0 ? "Input" : "Output", 128);
        bus.busType = 0; bus.flags = 1; // main, default active
        return kResultOk;
    }
    tresult getRoutingInfo(RoutingInfo&, RoutingInfo&) override { return kNotImplemented; }
    tresult activateBus(int32_t, int32_t, int32_t, TBool) override { return kResultOk; }
    tresult setActive(TBool state) override {
        __atomic_store_n(&active, state ? 1 : 0, __ATOMIC_SEQ_CST);
        if (wakeEvent) SetEvent(wakeEvent);
        return kResultOk;
    }
    tresult setState(IBStream* s) override { return loadState(s); }
    tresult getState(IBStream* s) override { return saveState(s); }

    // ---- IAudioProcessor
    tresult setBusArrangements(SpeakerArrangement* ins, int32_t nIn, SpeakerArrangement* outs, int32_t nOut) override {
        if (nIn != 1 || nOut != 1 || !ins || !outs) return kResultFalse;
        if (ins[0] != outs[0]) return kResultFalse;
        if (ins[0] == kStereo) { arrangement = kStereo; numCh = 2; return kResultOk; }
        if (ins[0] == kMono)   { arrangement = kMono;   numCh = 1; return kResultOk; }
        return kResultFalse;
    }
    tresult getBusArrangement(int32_t, int32_t index, SpeakerArrangement& arr) override {
        if (index != 0) return kInvalidArgument;
        arr = arrangement; return kResultOk;
    }
    tresult canProcessSampleSize(int32_t s) override { return s == 0 ? kResultOk : kResultFalse; }
    uint32_t getLatencySamples() override { return 0; }
    tresult setupProcessing(ProcessSetup& setup) override {
        if (setup.sampleRate > 1000 && setup.sampleRate != sampleRate) {
            sampleRate = setup.sampleRate;
            bumpGeneration();
        }
        return kResultOk;
    }
    tresult setProcessing(TBool) override { return kResultOk; }

    tresult process(ProcessData& d) override {
        if (d.inputParameterChanges) {
            int32_t n = d.inputParameterChanges->getParameterCount();
            for (int32_t i = 0; i < n; ++i) {
                IParamValueQueue* q = d.inputParameterChanges->getParameterData(i);
                if (!q) continue;
                int32_t pc = q->getPointCount();
                int32_t off; ParamValue v;
                if (pc > 0 && q->getPoint(pc - 1, off, v) == kResultOk) applyParam(q->getParameterId(), v);
            }
        }
        // Report the send status to the host's generic UI when it changes.
        int st = __atomic_load_n(&status, __ATOMIC_RELAXED);
        if (st != reportedStatus && d.outputParameterChanges) {
            ParamID pid = kParamStatus; int32_t qi = 0, pi = 0;
            IParamValueQueue* q = d.outputParameterChanges->addParameterData(pid, qi);
            if (q && q->addPoint(0, statusToNorm(st), pi) == kResultOk) reportedStatus = st;
        }
        if (d.numSamples <= 0 || d.numInputs < 1 || d.numOutputs < 1 || !d.inputs || !d.outputs) return kResultOk;
        if (d.symbolicSampleSize != 0) return kResultOk;

        AudioBusBuffers& in = d.inputs[0];
        AudioBusBuffers& out = d.outputs[0];
        const int32_t ns = d.numSamples;
        float* inL = (in.numChannels > 0 && in.channelBuffers32) ? in.channelBuffers32[0] : nullptr;
        float* inR = (in.numChannels > 1 && in.channelBuffers32) ? in.channelBuffers32[1] : inL;

        // 1) send a copy to the WASAPI device
        float target = send ? (float)(2.0 * level * level) : 0.0f;
        if (inL) pushToRing(inL, inR, ns, lastGain, target);
        lastGain = target;

        // 2) local pass-through (your ASIO monitoring)
        if (out.channelBuffers32) {
            for (int32_t c = 0; c < out.numChannels; ++c) {
                float* dst = out.channelBuffers32[c];
                if (!dst) continue;
                float* src = (in.channelBuffers32 && c < in.numChannels) ? in.channelBuffers32[c] : inL;
                if (monitor && src) { if (src != dst) memcpy(dst, src, sizeof(float) * ns); }
                else memset(dst, 0, sizeof(float) * ns);
            }
            out.silenceFlags = monitor ? in.silenceFlags : ((out.numChannels >= 64) ? ~0ull : ((1ull << out.numChannels) - 1));
        }
        return kResultOk;
    }
    uint32_t getTailSamples() override { return 0; }

    // ---- IEditController
    tresult setComponentState(IBStream* s) override { return loadState(s); }
    int32_t getParameterCount() override { return kNumParams; }
    tresult getParameterInfo(int32_t i, ParameterInfo& info) override {
        if (i < 0 || i >= kNumParams) return kInvalidArgument;
        memset(&info, 0, sizeof(info));
        info.id = (ParamID)i; info.unitId = 0;
        switch (i) {
        case kParamDevice:
            acopyw(info.title, "Send To Device", 128); acopyw(info.shortTitle, "Device", 128);
            info.stepCount = mx(1, numDevices - 1); info.defaultNormalizedValue = 0;
            info.flags = (1 << 3); // list (not automatable: switching devices mid-song is a bad idea)
            break;
        case kParamLevel:
            acopyw(info.title, "Send Level", 128); acopyw(info.shortTitle, "Level", 128); acopyw(info.units, "dB", 128);
            info.stepCount = 0; info.defaultNormalizedValue = 0.70710678118654752; info.flags = 1;
            break;
        case kParamMonitor:
            acopyw(info.title, "Local Monitor (ASIO)", 128); acopyw(info.shortTitle, "Monitor", 128);
            info.stepCount = 1; info.defaultNormalizedValue = 1; info.flags = 1 | (1 << 3);
            break;
        case kParamSend:
            acopyw(info.title, "Send On", 128); acopyw(info.shortTitle, "Send", 128);
            info.stepCount = 1; info.defaultNormalizedValue = 1; info.flags = 1 | (1 << 3);
            break;
        case kParamStatus:
            acopyw(info.title, "Status", 128); acopyw(info.shortTitle, "Status", 128);
            info.stepCount = kNumStatus - 1; info.defaultNormalizedValue = 0;
            info.flags = (1 << 1) | (1 << 3); // read-only list
            break;
        }
        return kResultOk;
    }
    tresult getParamStringByValue(ParamID id, ParamValue v, String128 str) override {
        switch (id) {
        case kParamDevice: { int idx = indexFromNorm(v); wcopy(str, devices[idx].name, 128); return kResultOk; }
        case kParamLevel: {
            double g = 2.0 * v * v;
            if (g < 1e-6) { acopyw(str, "-inf", 128); return kResultOk; }
            fmt1(str, 20.0 * ln(g) / 2.302585092994046); return kResultOk;
        }
        case kParamMonitor: case kParamSend: acopyw(str, v >= 0.5 ? "On" : "Off", 128); return kResultOk;
        case kParamStatus: acopyw(str, kStatusNames[statusFromNorm(v)], 128); return kResultOk;
        }
        return kInvalidArgument;
    }
    tresult getParamValueByString(ParamID, wchar_t*, ParamValue&) override { return kResultFalse; }
    ParamValue normalizedParamToPlain(ParamID id, ParamValue v) override {
        if (id == kParamDevice) return (ParamValue)indexFromNorm(v);
        if (id == kParamStatus) return (ParamValue)statusFromNorm(v);
        if (id == kParamMonitor || id == kParamSend) return v >= 0.5 ? 1 : 0;
        return v;
    }
    ParamValue plainParamToNormalized(ParamID id, ParamValue p) override {
        if (id == kParamDevice) return normFromIndex((int)(p + 0.5));
        return p;
    }
    ParamValue getParamNormalized(ParamID id) override {
        switch (id) {
        case kParamDevice: return normFromIndex(deviceIndex);
        case kParamLevel: return level;
        case kParamMonitor: return monitor ? 1 : 0;
        case kParamSend: return send ? 1 : 0;
        case kParamStatus: return statusToNorm(__atomic_load_n(&status, __ATOMIC_RELAXED));
        }
        return 0;
    }
    tresult setParamNormalized(ParamID id, ParamValue v) override { applyParam(id, v); return kResultOk; }
    tresult setComponentHandler(FUnknown*) override { return kResultOk; }
    void* createView(FIDString) override { return nullptr; } // host's generic parameter UI

private:
    // ---- params
    int indexFromNorm(double v) {
        int steps = mx(1, numDevices - 1);
        int i = (int)(v * steps + 0.5);
        if (i < 0) i = 0; if (i > numDevices - 1) i = numDevices - 1;
        return i;
    }
    double normFromIndex(int i) { int steps = mx(1, numDevices - 1); return (double)i / steps; }
    static int statusFromNorm(double v) { int i = (int)(v * (kNumStatus - 1) + 0.5); return i < 0 ? 0 : (i >= kNumStatus ? kNumStatus - 1 : i); }
    static double statusToNorm(int s) { return (double)s / (kNumStatus - 1); }
    void setStatus(int s) { __atomic_store_n(&status, s, __ATOMIC_RELAXED); }
    void applyParam(ParamID id, double v) {
        if (v < 0) v = 0; if (v > 1) v = 1;
        switch (id) {
        case kParamDevice: { int i = indexFromNorm(v); if (i != deviceIndex) { deviceIndex = i; bumpGeneration(); } break; }
        case kParamLevel: level = v; break;
        case kParamMonitor: monitor = v >= 0.5; break;
        case kParamSend: send = v >= 0.5; break;
        default: break; // Status is read-only
        }
    }
    void bumpGeneration() {
        __atomic_add_fetch(&generation, 1, __ATOMIC_SEQ_CST);
        if (wakeEvent) SetEvent(wakeEvent);
    }

    // ---- state
    tresult saveState(IBStream* s) {
        if (!s) return kInvalidArgument;
        SavedState st; memset(&st, 0, sizeof(st));
        st.magic = kMagic; st.version = 1; st.level = level; st.monitor = monitor; st.send = send;
        wcopy(st.deviceName, devices[deviceIndex].name, 128);
        int32_t w = 0;
        return s->write(&st, sizeof(st), &w);
    }
    tresult loadState(IBStream* s) {
        if (!s) return kInvalidArgument;
        SavedState st; memset(&st, 0, sizeof(st));
        int32_t r = 0;
        if (s->read(&st, sizeof(st), &r) != kResultOk || r != (int32_t)sizeof(st) || st.magic != kMagic) return kResultFalse;
        st.deviceName[127] = 0;
        level = (st.level >= 0 && st.level <= 1) ? st.level : level;
        monitor = st.monitor ? 1 : 0; send = st.send ? 1 : 0;
        int found = 0;
        for (int i = 0; i < numDevices; ++i) if (wequal(devices[i].name, st.deviceName)) { found = i; break; }
        if (found != deviceIndex) { deviceIndex = found; bumpGeneration(); }
        return kResultOk;
    }

    // ---- lock-free single-producer/single-consumer ring (interleaved stereo)
    void pushToRing(const float* L, const float* R, int32_t n, float g0, float g1) {
        uint32_t w = __atomic_load_n(&ringWrite, __ATOMIC_RELAXED);
        uint32_t r = __atomic_load_n(&ringRead, __ATOMIC_ACQUIRE);
        uint32_t freeFrames = kRingFrames - (w - r);
        uint32_t cnt = mn((uint32_t)n, freeFrames);
        float step = (g1 - g0) / (float)n, g = g0;
        for (uint32_t i = 0; i < cnt; ++i, g += step) {
            uint32_t k = ((w + i) & (kRingFrames - 1)) * 2;
            float l = L[i] * g, rr = R[i] * g;
            // never send NaN/inf or wild overs to your friends' ears
            if (!(l > -4.0f && l < 4.0f)) l = 0.0f;
            if (!(rr > -4.0f && rr < 4.0f)) rr = 0.0f;
            ring[k] = l; ring[k + 1] = rr;
        }
        __atomic_store_n(&ringWrite, w + cnt, __ATOMIC_RELEASE);
    }

    // ---- WASAPI worker thread
    static DWORD threadMain(void* p) { ((StreamSend*)p)->workerLoop(); return 0; }
    void startWorker() {
        wakeEvent = CreateEventW(nullptr, 0, 0, nullptr);
        readyEvent = CreateEventW(nullptr, 1, 0, nullptr);
        stopFlag = 0;
        thread = CreateThread(nullptr, 0, &StreamSend::threadMain, this, 0, nullptr);
        if (thread) WaitForSingleObject(readyEvent, 4000); // device list is needed by getParameterInfo
    }
    void stopWorker() {
        if (!thread) return;
        __atomic_store_n(&stopFlag, 1, __ATOMIC_SEQ_CST);
        SetEvent(wakeEvent);
        WaitForSingleObject(thread, 5000);
        CloseHandle(thread); thread = nullptr;
        CloseHandle(wakeEvent); wakeEvent = nullptr;
        CloseHandle(readyEvent); readyEvent = nullptr;
    }
    bool stopping() { return __atomic_load_n(&stopFlag, __ATOMIC_SEQ_CST) != 0; }

    void enumerate(IMMDeviceEnumerator* en) {
        IMMDeviceCollection* coll = nullptr;
        if (FAILED(en->EnumAudioEndpoints(0 /*eRender*/, 1 /*ACTIVE*/, &coll)) || !coll) return;
        uint32_t cnt = 0; coll->GetCount(&cnt);
        for (uint32_t i = 0; i < cnt && numDevices < kMaxDevices; ++i) {
            IMMDevice* dev = nullptr;
            if (FAILED(coll->Item(i, &dev)) || !dev) continue;
            DeviceEntry& e = devices[numDevices];
            wchar_t* id = nullptr;
            if (!FAILED(dev->GetId(&id)) && id) { wcopy(e.id, id, 256); CoTaskMemFree(id); }
            IPropertyStore* ps = nullptr;
            acopyw(e.name, "Unknown device", 128);
            if (!FAILED(dev->OpenPropertyStore(0, &ps)) && ps) {
                PROPVARIANT pv; memset(&pv, 0, sizeof(pv));
                if (!FAILED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == 31 && pv.pwszVal) wcopy(e.name, pv.pwszVal, 128);
                PropVariantClear(&pv);
                ps->Release();
            }
            dev->Release();
            if (e.id[0]) ++numDevices;
        }
        coll->Release();
    }

    // Find a device's current ID by its friendly name (IDs can change if a device is re-plugged).
    IMMDevice* findByName(IMMDeviceEnumerator* en, const wchar_t* name, const char* contains) {
        IMMDeviceCollection* coll = nullptr;
        if (FAILED(en->EnumAudioEndpoints(0 /*eRender*/, 1 /*ACTIVE*/, &coll)) || !coll) return nullptr;
        uint32_t cnt = 0; coll->GetCount(&cnt);
        IMMDevice* found = nullptr;
        for (uint32_t i = 0; i < cnt && !found; ++i) {
            IMMDevice* dev = nullptr;
            if (FAILED(coll->Item(i, &dev)) || !dev) continue;
            IPropertyStore* ps = nullptr;
            bool match = false;
            if (!FAILED(dev->OpenPropertyStore(0, &ps)) && ps) {
                PROPVARIANT pv; memset(&pv, 0, sizeof(pv));
                if (!FAILED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == 31 && pv.pwszVal)
                    match = name ? wequal(pv.pwszVal, name) : wcontains_ci(pv.pwszVal, contains);
                PropVariantClear(&pv);
                ps->Release();
            }
            if (match) found = dev; else dev->Release();
        }
        coll->Release();
        return found;
    }

    // Returns the device to open; *followsDefault is set when it is the Windows default output.
    IMMDevice* pickDevice(IMMDeviceEnumerator* en, int idx, bool* followsDefault) {
        IMMDevice* dev = nullptr;
        *followsDefault = false;
        if (idx == 0) {
            dev = findByName(en, nullptr, "cable input");
            if (dev) return dev;
            idx = 1;
        }
        if (idx == 1) { *followsDefault = true; en->GetDefaultAudioEndpoint(0 /*eRender*/, 0 /*eConsole*/, &dev); return dev; }
        if (en->GetDevice(devices[idx].id, &dev) == 0 && dev) {
            DWORD state = 0;
            if (!FAILED(dev->GetState(&state)) && state == 1) return dev;
            dev->Release(); dev = nullptr;
        }
        return findByName(en, devices[idx].name, nullptr);
    }

    // Writes the default render device's ID into out (empty on failure).
    static void defaultDeviceId(IMMDeviceEnumerator* en, wchar_t* out, int cap) {
        out[0] = 0;
        IMMDevice* d = nullptr;
        if (FAILED(en->GetDefaultAudioEndpoint(0, 0, &d)) || !d) return;
        wchar_t* id = nullptr;
        if (!FAILED(d->GetId(&id)) && id) { wcopy(out, id, cap); CoTaskMemFree(id); }
        d->Release();
    }

    void workerLoop() {
        CoInitializeEx(nullptr, 0 /*COINIT_MULTITHREADED*/);
        SetThreadPriority(GetCurrentThread(), 2 /*THREAD_PRIORITY_HIGHEST*/);
        IMMDeviceEnumerator* en = nullptr;
        CoCreateInstance(CLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, IID_IMMDeviceEnumerator, (void**)&en);
        if (en) enumerate(en);
        SetEvent(readyEvent);
        while (!stopping()) {
            if (!en || !__atomic_load_n(&active, __ATOMIC_SEQ_CST)) {
                setStatus(en ? kStatusIdle : kStatusError);
                WaitForSingleObject(wakeEvent, 250);
                continue;
            }
            if (!runStream(en) && !stopping()) WaitForSingleObject(wakeEvent, 1000); // error: retry in a second
        }
        setStatus(kStatusIdle);
        if (en) en->Release();
        CoUninitialize();
    }

    // Returns false on error (caller waits a second and retries).
    bool runStream(IMMDeviceEnumerator* en) {
        setStatus(kStatusStarting);
        uint32_t gen = __atomic_load_n(&generation, __ATOMIC_SEQ_CST);
        double sr = sampleRate;
        bool followsDefault = false;
        IMMDevice* dev = pickDevice(en, deviceIndex, &followsDefault);
        if (!dev) { setStatus(kStatusNoDevice); OutputDebugStringW(L"[StreamSend] output device not found\n"); return false; }
        wchar_t defId[256]; defId[0] = 0;
        if (followsDefault) defaultDeviceId(en, defId, 256);

        WAVEFORMATEXTENSIBLE wf; memset(&wf, 0, sizeof(wf));
        wf.Format.wFormatTag = 0xFFFE; wf.Format.nChannels = 2;
        wf.Format.nSamplesPerSec = (uint32_t)(sr + 0.5);
        wf.Format.wBitsPerSample = 32; wf.Format.nBlockAlign = 8;
        wf.Format.nAvgBytesPerSec = wf.Format.nSamplesPerSec * 8;
        wf.Format.cbSize = 22; wf.wValidBitsPerSample = 32; wf.dwChannelMask = 3;
        wf.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;

        const DWORD convert = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        IAudioClient* ac = nullptr;
        bool eventMode = true;
        HRESULT hr = dev->Activate(IID_IAudioClient, CLSCTX_ALL, nullptr, (void**)&ac);
        if (!FAILED(hr) && ac) hr = ac->Initialize(0, convert | AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 200000 /*20ms*/, 0, &wf.Format, nullptr);
        if (FAILED(hr) || !ac) {
            if (ac) { ac->Release(); ac = nullptr; }
            eventMode = false;
            hr = dev->Activate(IID_IAudioClient, CLSCTX_ALL, nullptr, (void**)&ac);
            if (!FAILED(hr) && ac) hr = ac->Initialize(0, convert, 400000 /*40ms*/, 0, &wf.Format, nullptr);
        }
        dev->Release();
        if (FAILED(hr) || !ac) { if (ac) ac->Release(); setStatus(kStatusError); OutputDebugStringW(L"[StreamSend] IAudioClient::Initialize failed\n"); return false; }

        HANDLE ev = nullptr;
        if (eventMode) { ev = CreateEventW(nullptr, 0, 0, nullptr); ac->SetEventHandle(ev); }
        uint32_t bufFrames = 0; ac->GetBufferSize(&bufFrames);
        IAudioRenderClient* rc = nullptr;
        ac->GetService(IID_IAudioRenderClient, (void**)&rc);
        if (!rc || !bufFrames) { ac->Release(); if (ev) CloseHandle(ev); setStatus(kStatusError); return false; }

        // Drop anything stale and start.
        __atomic_store_n(&ringRead, __atomic_load_n(&ringWrite, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
        readFrac = 0;
        ac->Start();
        setStatus(kStatusSending);

        // Latency control: aim for ~30 ms queued in our ring. The DAW's clock and the output
        // device's clock never match exactly, so instead of dropping chunks (audible clicks) the
        // read speed is nudged by at most +/-0.5% with linear interpolation, which is inaudible.
        const double target = sr * 0.030;
        const uint32_t prime = (uint32_t)(sr * 0.030), hardMax = (uint32_t)(sr * 0.200);
        bool primed = false, ok = true;
        uint64_t nextDefaultCheck = GetTickCount64() + 1000;
        while (!stopping() && __atomic_load_n(&active, __ATOMIC_SEQ_CST) && gen == __atomic_load_n(&generation, __ATOMIC_SEQ_CST)) {
            if (eventMode) WaitForSingleObject(ev, 100); else Sleep(5);

            if (followsDefault && GetTickCount64() >= nextDefaultCheck) {
                nextDefaultCheck = GetTickCount64() + 1000;
                wchar_t now[256]; defaultDeviceId(en, now, 256);
                if (now[0] && !wequal(now, defId)) break; // Windows default changed: reopen on the new one
            }

            uint32_t pad = 0;
            if (FAILED(ac->GetCurrentPadding(&pad))) { ok = false; break; } // device unplugged etc.
            uint32_t avail = bufFrames > pad ? bufFrames - pad : 0;
            uint32_t r = __atomic_load_n(&ringRead, __ATOMIC_RELAXED);
            uint32_t w = __atomic_load_n(&ringWrite, __ATOMIC_ACQUIRE);
            uint32_t fill = w - r;
            if (fill > hardMax) { // way behind (e.g. a stall): jump forward once
                r += fill - (uint32_t)target; fill = (uint32_t)target; readFrac = 0;
                __atomic_store_n(&ringRead, r, __ATOMIC_RELEASE);
            }
            if (!primed) { if (fill >= prime) primed = true; else continue; }
            if (fill < 3) { primed = false; continue; } // ran dry (DAW stopped): re-prime

            double err = ((double)fill - target) / target;
            if (err > 1) err = 1; if (err < -1) err = -1;
            double ratio = 1.0 + 0.005 * err;
            double usable = (double)(fill - 2) - readFrac;
            uint32_t n = mn(avail, (uint32_t)(usable / ratio));
            if (!n) continue;

            uint8_t* data = nullptr;
            if (FAILED(rc->GetBuffer(n, &data)) || !data) { ok = false; break; }
            float* outp = (float*)data;
            double frac = readFrac;
            for (uint32_t i = 0; i < n; ++i) {
                uint32_t k0 = (r & (kRingFrames - 1)) * 2, k1 = ((r + 1) & (kRingFrames - 1)) * 2;
                float f = (float)frac;
                outp[2 * i]     = ring[k0]     + (ring[k1]     - ring[k0])     * f;
                outp[2 * i + 1] = ring[k0 + 1] + (ring[k1 + 1] - ring[k0 + 1]) * f;
                frac += ratio;
                uint32_t adv = (uint32_t)frac;
                r += adv; frac -= adv;
            }
            readFrac = frac;
            rc->ReleaseBuffer(n, 0);
            __atomic_store_n(&ringRead, r, __ATOMIC_RELEASE);
        }
        ac->Stop();
        rc->Release();
        ac->Release();
        if (ev) CloseHandle(ev);
        if (!ok) setStatus(kStatusError);
        return ok;
    }

    int32_t refCount;
    int32_t initCount = 0;
    double level; int monitor, send;
    int deviceIndex; // read by worker; written by host threads (benign int race)
    double sampleRate;
    SpeakerArrangement arrangement; int32_t numCh;
    float lastGain;

    float* ring;
    uint32_t ringWrite = 0, ringRead = 0;
    int32_t active = 0, stopFlag = 0;
    uint32_t generation = 0;
    int32_t status = kStatusIdle;   // written by worker
    int32_t reportedStatus = -1;    // audio thread only
    double readFrac = 0;            // worker only: fractional read position for drift correction
    HANDLE thread = nullptr, wakeEvent = nullptr, readyEvent = nullptr;

    DeviceEntry devices[kMaxDevices];
    int numDevices;
};

// ---------------------------------------------------------------------------
// Factory and exports
// ---------------------------------------------------------------------------
class Factory : public IPluginFactory2 {
public:
    tresult queryInterface(const TUID iid, void** obj) override {
        if (iidEq(iid, IID_FUnknown) || iidEq(iid, IID_IPluginFactory) || iidEq(iid, IID_IPluginFactory2)) { *obj = this; return kResultOk; }
        *obj = nullptr; return kNoInterface;
    }
    uint32_t addRef() override { return 1; }
    uint32_t release() override { return 1; }
    tresult getFactoryInfo(PFactoryInfo* info) override {
        memset(info, 0, sizeof(*info));
        acopy(info->vendor, "StreamSend", 64);
        info->flags = 1 << 4; // kUnicode
        return kResultOk;
    }
    int32_t countClasses() override { return 1; }
    tresult getClassInfo(int32_t index, PClassInfo* info) override {
        if (index != 0) return kInvalidArgument;
        memset(info, 0, sizeof(*info));
        memcpy(info->cid, &CID_StreamSend, 16);
        info->cardinality = 0x7FFFFFFF;
        acopy(info->category, "Audio Module Class", 32);
        acopy(info->name, "StreamSend", 64);
        return kResultOk;
    }
    tresult getClassInfo2(int32_t index, PClassInfo2* info) override {
        if (index != 0) return kInvalidArgument;
        memset(info, 0, sizeof(*info));
        memcpy(info->cid, &CID_StreamSend, 16);
        info->cardinality = 0x7FFFFFFF;
        acopy(info->category, "Audio Module Class", 32);
        acopy(info->name, "StreamSend", 64);
        info->classFlags = 0;
        acopy(info->subCategories, "Fx|Tools", 128);
        acopy(info->vendor, "StreamSend", 64);
        acopy(info->version, "1.1.0", 64);
        acopy(info->sdkVersion, "VST 3.7.9", 64);
        return kResultOk;
    }
    tresult createInstance(FIDString cid, FIDString iid, void** obj) override {
        if (!obj) return kInvalidArgument;
        *obj = nullptr;
        if (!iidEq(cid, CID_StreamSend)) return kNoInterface;
        StreamSend* p = new StreamSend();
        if (!p) return kNoInterface;
        tresult r = p->queryInterface(iid, obj);
        p->release(); // queryInterface took its own reference
        return r;
    }
};

static Factory* gFactory = nullptr;

extern "C" {
__declspec(dllexport) FUnknown* GetPluginFactory() {
    if (!gFactory) gFactory = new Factory();
    return gFactory;
}
__declspec(dllexport) bool InitDll() { return true; }
__declspec(dllexport) bool ExitDll() { return true; }
int DllMain(void*, DWORD, void*) { return 1; }
}

// ABI sanity checks (sizes per the VST3 headers' natural x64 layout)
static_assert(sizeof(BusInfo) == 276, "BusInfo");
static_assert(sizeof(ParameterInfo) == 792, "ParameterInfo");
static_assert(sizeof(ProcessSetup) == 24, "ProcessSetup");
static_assert(sizeof(AudioBusBuffers) == 24, "AudioBusBuffers");
static_assert(offsetof(ProcessData, inputs) == 24 && sizeof(ProcessData) == 80, "ProcessData");
static_assert(sizeof(PClassInfo) == 116 && sizeof(PClassInfo2) == 440, "PClassInfo");
static_assert(sizeof(PFactoryInfo) == 452, "PFactoryInfo");
static_assert(sizeof(WAVEFORMATEXTENSIBLE) == 40 && sizeof(PROPVARIANT) == 24, "WASAPI structs");
