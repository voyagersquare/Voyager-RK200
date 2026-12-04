#pragma once
#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <functional>
#include <atomic>
#include <algorithm>

namespace su200 {

// ===========================================================================
// Binary-Exact Steinberg ASIO 2.1/2.3 COM ABI for Windows x64
// Matches official asio.h (#pragma pack(push, 4)) and iasiodrv.h vtable order.
// ===========================================================================
#pragma pack(push, 4)

typedef long   ASIOBool;
typedef long   ASIOError;
typedef long   ASIOSampleType;
typedef double ASIOSampleRate;

enum : long {
    ASIOFalse = 0,
    ASIOTrue  = 1
};

enum : long {
    ASE_OK               = 0,
    ASE_SUCCESS          = 0x3f4847a0,
    ASE_NotPresent       = -1000,
    ASE_HWMalfunction    = -999,
    ASE_InvalidParameter = -998,
    ASE_InvalidMode      = -997,
    ASE_SPNotAdvancing   = -996,
    ASE_NoClock          = -995,
    ASE_NoMemory         = -994
};

enum : long {
    ASIOSTInt16MSB   = 0,
    ASIOSTInt24MSB   = 1,
    ASIOSTInt32MSB   = 2,
    ASIOSTFloat32MSB = 3,
    ASIOSTFloat64MSB = 4,
    ASIOSTInt32MSB16 = 8,
    ASIOSTInt32MSB18 = 9,
    ASIOSTInt32MSB20 = 10,
    ASIOSTInt32MSB24 = 11,
    ASIOSTInt16LSB   = 16,
    ASIOSTInt24LSB   = 17,
    ASIOSTInt32LSB   = 18,
    ASIOSTFloat32LSB = 19,
    ASIOSTFloat64LSB = 20,
    ASIOSTInt32LSB16 = 24,
    ASIOSTInt32LSB18 = 25,
    ASIOSTInt32LSB20 = 26,
    ASIOSTInt32LSB24 = 27
};

enum : long {
    kAsioSelectorSupported = 1,
    kAsioEngineVersion     = 2,
    kAsioResetRequest      = 3,
    kAsioBufferSizeChange  = 4,
    kAsioResyncRequest     = 5,
    kAsioLatenciesChanged  = 6,
    kAsioSupportsTimeInfo  = 7,
    kAsioSupportsTimeCode  = 8,
    kAsioMMCCommand        = 9,
    kAsioSupportsInputMonitor = 10,
    kAsioOverload          = 15
};

struct ASIOSamples   { unsigned long hi; unsigned long lo; };
struct ASIOTimeStamp { unsigned long hi; unsigned long lo; };

struct ASIOClockSource {
    long index;
    long associatedChannel;
    long associatedGroup;
    ASIOBool isCurrentSource;
    char name[32];
};

struct ASIOChannelInfo {
    long channel;
    ASIOBool isInput;
    ASIOBool isActive;
    long channelGroup;
    ASIOSampleType type;
    char name[32];
};

struct ASIOBufferInfo {
    ASIOBool isInput;
    long channelNum;
    void* buffers[2];
};

struct ASIOTimeCode {
    double speed;
    ASIOSamples timeCodeSamples;
    unsigned long flags;
    char future[64];
};

struct AsioTimeInfo {
    double speed;
    ASIOTimeStamp systemTime;
    ASIOSamples samplePosition;
    ASIOSampleRate sampleRate;
    unsigned long flags;
    char reserved[12];
};

struct ASIOTime {
    long reserved[4];
    AsioTimeInfo timeInfo;
    ASIOTimeCode timeCode;
};

struct ASIOCallbacks {
    void (__cdecl *bufferSwitch)(long doubleBufferIndex, ASIOBool directProcess);
    void (__cdecl *sampleRateDidChange)(ASIOSampleRate sRate);
    long (__cdecl *asioMessage)(long selector, long value, void* message, double* opt);
    ASIOTime* (__cdecl *bufferSwitchTimeInfo)(ASIOTime* params, long doubleBufferIndex, ASIOBool directProcess);
};

// Official Steinberg IASIO COM interface (inherits IUnknown, 21 virtual methods)
struct IASIO : public IUnknown {
    virtual ASIOBool  init(void* sysHandle) = 0;
    virtual void      getDriverName(char* name) = 0;
    virtual long      getDriverVersion() = 0;
    virtual void      getErrorMessage(char* string) = 0;
    virtual ASIOError start() = 0;
    virtual ASIOError stop() = 0;
    virtual ASIOError getChannels(long* numInputChannels, long* numOutputChannels) = 0;
    virtual ASIOError getLatencies(long* inputLatency, long* outputLatency) = 0;
    virtual ASIOError getBufferSize(long* minSize, long* maxSize, long* preferredSize, long* granularity) = 0;
    virtual ASIOError canSampleRate(ASIOSampleRate sampleRate) = 0;
    virtual ASIOError getSampleRate(ASIOSampleRate* sampleRate) = 0;
    virtual ASIOError setSampleRate(ASIOSampleRate sampleRate) = 0;
    virtual ASIOError getClockSources(ASIOClockSource* clocks, long* numSources) = 0;
    virtual ASIOError setClockSource(long reference) = 0;
    virtual ASIOError getSamplePosition(ASIOSamples* sPos, ASIOTimeStamp* tStamp) = 0;
    virtual ASIOError getChannelInfo(ASIOChannelInfo* info) = 0;
    virtual ASIOError createBuffers(ASIOBufferInfo* bufferInfos, long numChannels, long bufferSize, ASIOCallbacks* callbacks) = 0;
    virtual ASIOError disposeBuffers() = 0;
    virtual ASIOError controlPanel() = 0;
    virtual ASIOError future(long selector, void* opt) = 0;
    virtual ASIOError outputReady() = 0;
};

#pragma pack(pop)

// ===========================================================================
// Native Windows 11 ASIO Driver Host
// ===========================================================================
struct AsioDriverDesc {
    std::wstring name;
    std::wstring clsidStr;
    CLSID clsid = {};
};

struct AsioStatusInfo {
    bool active          = false;
    std::wstring driverName;
    double sampleRate    = 44100.0;
    long bufferSize      = 0;
    long inputChannels   = 0;
    long outputChannels  = 0;
    long inputLatency    = 0;
    long outputLatency   = 0;
    std::wstring lastError;
};

class AsioAudioEngine {
public:
    using RenderCallback = std::function<void(const float* inStereo, float* outStereo, int frames, float sr)>;

    ~AsioAudioEngine() { close(); }

    // Enumerate all 64-bit ASIO drivers installed in HKLM\SOFTWARE\ASIO
    static std::vector<AsioDriverDesc> enumerateDrivers() {
        std::vector<AsioDriverDesc> list;
        HKEY hRoot = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ASIO", 0, KEY_READ | KEY_WOW64_64KEY, &hRoot) != ERROR_SUCCESS) {
            return list;
        }
        wchar_t subName[256];
        for (DWORD idx = 0; ; ++idx) {
            DWORD nameLen = 256;
            if (RegEnumKeyExW(hRoot, idx, subName, &nameLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
                break;

            HKEY hSub = nullptr;
            if (RegOpenKeyExW(hRoot, subName, 0, KEY_READ | KEY_WOW64_64KEY, &hSub) == ERROR_SUCCESS) {
                wchar_t clsidBuf[128] = {};
                wchar_t descBuf[256] = {};
                DWORD cbClsid = sizeof(clsidBuf);
                DWORD cbDesc  = sizeof(descBuf);
                if (RegQueryValueExW(hSub, L"CLSID", nullptr, nullptr, reinterpret_cast<LPBYTE>(clsidBuf), &cbClsid) == ERROR_SUCCESS) {
                    CLSID clsid = {};
                    if (SUCCEEDED(CLSIDFromString(clsidBuf, &clsid))) {
                        AsioDriverDesc d;
                        d.clsidStr = clsidBuf;
                        d.clsid = clsid;
                        if (RegQueryValueExW(hSub, L"Description", nullptr, nullptr, reinterpret_cast<LPBYTE>(descBuf), &cbDesc) == ERROR_SUCCESS && descBuf[0] != L'\0') {
                            d.name = descBuf;
                        } else {
                            d.name = subName;
                        }
                        list.push_back(std::move(d));
                    }
                }
                RegCloseKey(hSub);
            }
        }
        RegCloseKey(hRoot);
        return list;
    }

    // Must be called on the STA UI thread (after CoInitialize(nullptr))
    bool open(const AsioDriverDesc& desc, HWND sysHandle, RenderCallback cb, std::function<void()> onResetReq = nullptr) {
        close();
        callback = std::move(cb);
        resetHandler = std::move(onResetReq);
        status = AsioStatusInfo{};
        status.driverName = desc.name;
        currentDesc = desc;

        // Steinberg ASIO COM rule: pass driver's CLSID as BOTH rclsid and riid!
        IASIO* drv = nullptr;
        HRESULT hr = CoCreateInstance(desc.clsid, nullptr, CLSCTX_INPROC_SERVER, desc.clsid, reinterpret_cast<void**>(&drv));
        if (FAILED(hr) || !drv) {
            status.lastError = L"CoCreateInstance failed (driver not 64-bit or DLL missing)";
            return false;
        }
        asio = drv;

        if (!asio->init(sysHandle)) {
            char errBuf[128] = {};
            asio->getErrorMessage(errBuf);
            status.lastError = utf8ToWide(errBuf[0] ? errBuf : "ASIO init() failed");
            close();
            return false;
        }

        long nIn = 0, nOut = 0;
        if (asio->getChannels(&nIn, &nOut) != ASE_OK || nOut < 1) {
            status.lastError = L"ASIO driver reports zero output channels";
            close();
            return false;
        }
        status.inputChannels = nIn;
        status.outputChannels = nOut;

        long minSz = 64, maxSz = 4096, prefSz = 256, gran = 0;
        if (asio->getBufferSize(&minSz, &maxSz, &prefSz, &gran) != ASE_OK || prefSz <= 0) {
            prefSz = std::clamp(256L, minSz, maxSz);
        }
        bufferSize = prefSz;
        status.bufferSize = bufferSize;

        // Prefer 44100 Hz if driver accepts it, otherwise keep driver's active hardware clock rate!
        double sr = 0.0;
        if (asio->getSampleRate(&sr) != ASE_OK || sr < 22050.0 || sr > 192000.0) {
            if (asio->canSampleRate(44100.0) == ASE_OK && asio->setSampleRate(44100.0) == ASE_OK) {
                sr = 44100.0;
            } else if (asio->canSampleRate(48000.0) == ASE_OK && asio->setSampleRate(48000.0) == ASE_OK) {
                sr = 48000.0;
            } else {
                asio->getSampleRate(&sr);
            }
        }
        if (sr < 22050.0 || sr > 192000.0) sr = 44100.0;
        sampleRate = sr;
        status.sampleRate = sr;

        // Allocate up to 2 input channels + 2 output channels
        activeInCh  = std::min(nIn, 2L);
        activeOutCh = std::min(nOut, 2L);
        totalActiveBufs = activeInCh + activeOutCh;
        std::memset(bufInfos, 0, sizeof(bufInfos));

        int idx = 0;
        for (long i = 0; i < activeInCh; ++i) {
            bufInfos[idx].isInput = ASIOTrue;
            bufInfos[idx].channelNum = i;
            ++idx;
        }
        for (long o = 0; o < activeOutCh; ++o) {
            bufInfos[idx].isInput = ASIOFalse;
            bufInfos[idx].channelNum = o;
            ++idx;
        }

        inScratch.assign((size_t)bufferSize * 2, 0.0f);
        outScratch.assign((size_t)bufferSize * 2, 0.0f);

        callbacks.bufferSwitch         = &AsioAudioEngine::sBufferSwitch;
        callbacks.sampleRateDidChange  = &AsioAudioEngine::sSampleRateDidChange;
        callbacks.asioMessage          = &AsioAudioEngine::sAsioMessage;
        callbacks.bufferSwitchTimeInfo = &AsioAudioEngine::sBufferSwitchTimeInfo;

        activeInstance() = this;

        if (asio->createBuffers(bufInfos, totalActiveBufs, bufferSize, &callbacks) != ASE_OK) {
            status.lastError = L"ASIO createBuffers() failed";
            close();
            return false;
        }
        buffersCreated = true;

        // Query exact sample format for each active channel
        for (int i = 0; i < totalActiveBufs; ++i) {
            ASIOChannelInfo ci = {};
            ci.channel = bufInfos[i].channelNum;
            ci.isInput = bufInfos[i].isInput;
            if (asio->getChannelInfo(&ci) == ASE_OK) {
                chanTypes[i] = ci.type;
            } else {
                chanTypes[i] = ASIOSTInt32LSB;
            }
        }

        asio->getLatencies(&status.inputLatency, &status.outputLatency);
        postOutput = (asio->outputReady() == ASE_OK);

        running.store(true, std::memory_order_release);
        if (asio->start() != ASE_OK) {
            running.store(false, std::memory_order_release);
            status.lastError = L"ASIO start() failed";
            close();
            return false;
        }

        status.active = true;
        return true;
    }

    void close() {
        running.store(false, std::memory_order_release);
        if (asio) {
            asio->stop();
            if (buffersCreated) {
                asio->disposeBuffers();
                buffersCreated = false;
            }
            asio->Release();
            asio = nullptr;
        }
        if (activeInstance() == this) {
            activeInstance() = nullptr;
        }
        status.active = false;
    }

    bool openControlPanel() {
        if (!asio) return false;
        return asio->controlPanel() == ASE_OK;
    }

    bool isActive() const { return status.active; }
    const AsioStatusInfo& getStatus() const { return status; }
    const AsioDriverDesc& getCurrentDesc() const { return currentDesc; }

private:
    static AsioAudioEngine*& activeInstance() {
        static AsioAudioEngine* inst = nullptr;
        return inst;
    }

    static std::wstring utf8ToWide(const char* s) {
        if (!s || !s[0]) return {};
        int sz = MultiByteToWideChar(CP_ACP, 0, s, -1, nullptr, 0);
        std::wstring w(std::max(0, sz - 1), L'\0');
        if (sz > 1) MultiByteToWideChar(CP_ACP, 0, s, -1, w.data(), sz - 1);
        return w;
    }

    static inline uint16_t bswap16(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }
    static inline uint32_t bswap32(uint32_t v) {
        return ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) |
               ((v & 0x00FF0000u) >> 8)  | ((v & 0xFF000000u) >> 24);
    }

    static void decodeChannelToFloat(const void* src, ASIOSampleType fmt, float* dstInterleaved, int stride, int frames) {
        if (!src) return;
        const uint8_t* b = static_cast<const uint8_t*>(src);
        switch (fmt) {
            case ASIOSTInt16LSB: {
                const int16_t* p = static_cast<const int16_t*>(src);
                for (int i = 0; i < frames; ++i) dstInterleaved[i * stride] = p[i] / 32768.0f;
                break;
            }
            case ASIOSTInt24LSB: {
                for (int i = 0; i < frames; ++i) {
                    int32_t v = (b[i * 3]) | (b[i * 3 + 1] << 8) | (b[i * 3 + 2] << 16);
                    if (v & 0x800000) v |= ~0xFFFFFF;
                    dstInterleaved[i * stride] = v / 8388608.0f;
                }
                break;
            }
            case ASIOSTInt32LSB: {
                const int32_t* p = static_cast<const int32_t*>(src);
                for (int i = 0; i < frames; ++i) dstInterleaved[i * stride] = (float)(p[i] / 2147483648.0);
                break;
            }
            case ASIOSTFloat32LSB: {
                const float* p = static_cast<const float*>(src);
                for (int i = 0; i < frames; ++i) dstInterleaved[i * stride] = p[i];
                break;
            }
            case ASIOSTFloat64LSB: {
                const double* p = static_cast<const double*>(src);
                for (int i = 0; i < frames; ++i) dstInterleaved[i * stride] = (float)p[i];
                break;
            }
            case ASIOSTInt32LSB16: {
                const int32_t* p = static_cast<const int32_t*>(src);
                for (int i = 0; i < frames; ++i) dstInterleaved[i * stride] = (p[i] & 0xFFFF) / 32768.0f;
                break;
            }
            case ASIOSTInt32LSB24: {
                const int32_t* p = static_cast<const int32_t*>(src);
                for (int i = 0; i < frames; ++i) {
                    int32_t v = p[i];
                    if (v & 0x800000) v |= ~0xFFFFFF;
                    dstInterleaved[i * stride] = v / 8388608.0f;
                }
                break;
            }
            case ASIOSTInt16MSB: {
                const uint16_t* p = static_cast<const uint16_t*>(src);
                for (int i = 0; i < frames; ++i) dstInterleaved[i * stride] = (int16_t)bswap16(p[i]) / 32768.0f;
                break;
            }
            case ASIOSTInt24MSB: {
                for (int i = 0; i < frames; ++i) {
                    int32_t v = (b[i * 3] << 16) | (b[i * 3 + 1] << 8) | (b[i * 3 + 2]);
                    if (v & 0x800000) v |= ~0xFFFFFF;
                    dstInterleaved[i * stride] = v / 8388608.0f;
                }
                break;
            }
            case ASIOSTInt32MSB: {
                const uint32_t* p = static_cast<const uint32_t*>(src);
                for (int i = 0; i < frames; ++i) dstInterleaved[i * stride] = (float)((int32_t)bswap32(p[i]) / 2147483648.0);
                break;
            }
            default:
                for (int i = 0; i < frames; ++i) dstInterleaved[i * stride] = 0.0f;
                break;
        }
    }

    static void encodeFloatToChannel(const float* srcInterleaved, int stride, void* dst, ASIOSampleType fmt, int frames) {
        if (!dst) return;
        uint8_t* b = static_cast<uint8_t*>(dst);
        switch (fmt) {
            case ASIOSTInt16LSB: {
                int16_t* p = static_cast<int16_t*>(dst);
                for (int i = 0; i < frames; ++i) {
                    float s = std::clamp(srcInterleaved[i * stride], -1.0f, 1.0f);
                    p[i] = (int16_t)std::lrint(s * 32767.0f);
                }
                break;
            }
            case ASIOSTInt24LSB: {
                for (int i = 0; i < frames; ++i) {
                    float s = std::clamp(srcInterleaved[i * stride], -1.0f, 1.0f);
                    int32_t v = (int32_t)std::lrint(s * 8388607.0f);
                    b[i * 3]     = (uint8_t)(v & 0xFF);
                    b[i * 3 + 1] = (uint8_t)((v >> 8) & 0xFF);
                    b[i * 3 + 2] = (uint8_t)((v >> 16) & 0xFF);
                }
                break;
            }
            case ASIOSTInt32LSB: {
                int32_t* p = static_cast<int32_t*>(dst);
                for (int i = 0; i < frames; ++i) {
                    double s = std::clamp((double)srcInterleaved[i * stride], -1.0, 1.0);
                    p[i] = (int32_t)std::llround(s * 2147483647.0);
                }
                break;
            }
            case ASIOSTFloat32LSB: {
                float* p = static_cast<float*>(dst);
                for (int i = 0; i < frames; ++i) p[i] = srcInterleaved[i * stride];
                break;
            }
            case ASIOSTFloat64LSB: {
                double* p = static_cast<double*>(dst);
                for (int i = 0; i < frames; ++i) p[i] = (double)srcInterleaved[i * stride];
                break;
            }
            case ASIOSTInt32LSB16: {
                int32_t* p = static_cast<int32_t*>(dst);
                for (int i = 0; i < frames; ++i) {
                    float s = std::clamp(srcInterleaved[i * stride], -1.0f, 1.0f);
                    p[i] = (int32_t)std::lrint(s * 32767.0f);
                }
                break;
            }
            case ASIOSTInt32LSB24: {
                int32_t* p = static_cast<int32_t*>(dst);
                for (int i = 0; i < frames; ++i) {
                    float s = std::clamp(srcInterleaved[i * stride], -1.0f, 1.0f);
                    p[i] = (int32_t)std::lrint(s * 8388607.0f);
                }
                break;
            }
            case ASIOSTInt16MSB: {
                uint16_t* p = static_cast<uint16_t*>(dst);
                for (int i = 0; i < frames; ++i) {
                    float s = std::clamp(srcInterleaved[i * stride], -1.0f, 1.0f);
                    p[i] = bswap16((uint16_t)(int16_t)std::lrint(s * 32767.0f));
                }
                break;
            }
            case ASIOSTInt24MSB: {
                for (int i = 0; i < frames; ++i) {
                    float s = std::clamp(srcInterleaved[i * stride], -1.0f, 1.0f);
                    int32_t v = (int32_t)std::lrint(s * 8388607.0f);
                    b[i * 3]     = (uint8_t)((v >> 16) & 0xFF);
                    b[i * 3 + 1] = (uint8_t)((v >> 8) & 0xFF);
                    b[i * 3 + 2] = (uint8_t)(v & 0xFF);
                }
                break;
            }
            case ASIOSTInt32MSB: {
                uint32_t* p = static_cast<uint32_t*>(dst);
                for (int i = 0; i < frames; ++i) {
                    double s = std::clamp((double)srcInterleaved[i * stride], -1.0, 1.0);
                    p[i] = bswap32((uint32_t)(int32_t)std::llround(s * 2147483647.0));
                }
                break;
            }
            default:
                break;
        }
    }

    void onBufferSwitch(long doubleBufferIndex) {
        if (!running.load(std::memory_order_acquire) || !asio) return;
        int frames = (int)bufferSize;
        if (frames <= 0 || doubleBufferIndex < 0 || doubleBufferIndex > 1) return;

        // Decode ASIO hardware input channels -> interleaved stereo float
        const float* inPtr = nullptr;
        if (activeInCh > 0) {
            decodeChannelToFloat(bufInfos[0].buffers[doubleBufferIndex], chanTypes[0], inScratch.data(), 2, frames);
            if (activeInCh >= 2) {
                decodeChannelToFloat(bufInfos[1].buffers[doubleBufferIndex], chanTypes[1], inScratch.data() + 1, 2, frames);
            } else {
                for (int i = 0; i < frames; ++i) inScratch[i * 2 + 1] = inScratch[i * 2];
            }
            inPtr = inScratch.data();
        }

        // Render Yamaha SU200 DSP directly into outScratch at exact ASIO hardware sample rate!
        if (callback) {
            callback(inPtr, outScratch.data(), frames, (float)sampleRate);
        } else {
            std::fill(outScratch.begin(), outScratch.end(), 0.0f);
        }

        // Encode interleaved stereo float -> ASIO hardware output channels
        int outBase = (int)activeInCh;
        if (activeOutCh >= 1) {
            encodeFloatToChannel(outScratch.data(), 2, bufInfos[outBase].buffers[doubleBufferIndex], chanTypes[outBase], frames);
        }
        if (activeOutCh >= 2) {
            encodeFloatToChannel(outScratch.data() + 1, 2, bufInfos[outBase + 1].buffers[doubleBufferIndex], chanTypes[outBase + 1], frames);
        }

        if (postOutput) {
            asio->outputReady();
        }
    }

    static void __cdecl sBufferSwitch(long doubleBufferIndex, ASIOBool) {
        if (auto* self = activeInstance()) self->onBufferSwitch(doubleBufferIndex);
    }

    static ASIOTime* __cdecl sBufferSwitchTimeInfo(ASIOTime* params, long doubleBufferIndex, ASIOBool) {
        if (auto* self = activeInstance()) self->onBufferSwitch(doubleBufferIndex);
        return params;
    }

    static void __cdecl sSampleRateDidChange(ASIOSampleRate sRate) {
        if (auto* self = activeInstance()) {
            if (sRate >= 22050.0 && sRate <= 192000.0) {
                self->sampleRate = sRate;
                self->status.sampleRate = sRate;
            }
        }
    }

    static long __cdecl sAsioMessage(long selector, long value, void*, double*) {
        auto* self = activeInstance();
        switch (selector) {
            case kAsioSelectorSupported:
                switch (value) {
                    case kAsioEngineVersion:
                    case kAsioResetRequest:
                    case kAsioBufferSizeChange:
                    case kAsioResyncRequest:
                    case kAsioLatenciesChanged:
                    case kAsioSupportsTimeInfo:
                    case kAsioOverload:
                        return 1L;
                    default:
                        return 0L;
                }
            case kAsioEngineVersion:
                return 2L;
            case kAsioSupportsTimeInfo:
                return 1L;
            case kAsioResetRequest:
                if (self && self->resetHandler) self->resetHandler();
                return 1L;
            case kAsioResyncRequest:
            case kAsioBufferSizeChange:
            case kAsioOverload:
                return 1L;
            case kAsioLatenciesChanged:
                if (self && self->asio) {
                    self->asio->getLatencies(&self->status.inputLatency, &self->status.outputLatency);
                }
                return 1L;
            default:
                return 0L;
        }
    }

    IASIO* asio = nullptr;
    bool buffersCreated = false;
    bool postOutput = false;
    std::atomic<bool> running{false};

    double sampleRate = 44100.0;
    long bufferSize = 256;
    long activeInCh = 0;
    long activeOutCh = 0;
    long totalActiveBufs = 0;

    ASIOBufferInfo bufInfos[4] = {};
    ASIOSampleType chanTypes[4] = {};
    ASIOCallbacks  callbacks = {};
    AsioDriverDesc currentDesc;
    AsioStatusInfo status;

    std::vector<float> inScratch;
    std::vector<float> outScratch;
    RenderCallback callback;
    std::function<void()> resetHandler;
};

} // namespace su200
#endif
