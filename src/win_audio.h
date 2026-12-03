#pragma once
#ifdef _WIN32
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <atomic>
#include <thread>
#include <vector>
#include <functional>
#include <cstring>
#include <algorithm>

#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif

namespace su200 {

// Lock-free SPSC stereo float ring buffer for WASAPI Capture -> Render audio bridge
class StereoRingBuffer {
public:
    explicit StereoRingBuffer(size_t capacityFrames = 16384)
        : cap(capacityFrames), buf(capacityFrames * 2, 0.0f) {}

    void push(const float* stereoIn, size_t frames) {
        size_t w = writePos.load(std::memory_order_relaxed);
        for (size_t i = 0; i < frames; ++i) {
            size_t idx = (w % cap) * 2;
            buf[idx]     = stereoIn[i * 2];
            buf[idx + 1] = stereoIn[i * 2 + 1];
            ++w;
        }
        writePos.store(w, std::memory_order_release);
    }

    size_t pop(float* stereoOut, size_t frames) {
        size_t w = writePos.load(std::memory_order_acquire);
        size_t r = readPos.load(std::memory_order_relaxed);
        size_t avail = (w >= r) ? (w - r) : 0;
        // Keep latency low if capture runs ahead
        if (avail > cap / 2) {
            r = w - frames;
            avail = frames;
        }
        size_t n = std::min(avail, frames);
        for (size_t i = 0; i < n; ++i) {
            size_t idx = (r % cap) * 2;
            stereoOut[i * 2]     = buf[idx];
            stereoOut[i * 2 + 1] = buf[idx + 1];
            ++r;
        }
        for (size_t i = n; i < frames; ++i) {
            stereoOut[i * 2] = 0.0f;
            stereoOut[i * 2 + 1] = 0.0f;
        }
        readPos.store(r, std::memory_order_release);
        return n;
    }

private:
    size_t cap;
    std::vector<float> buf;
    std::atomic<size_t> writePos{0};
    std::atomic<size_t> readPos{0};
};

// Native Windows 11 WASAPI Shared-Mode Audio Engine (44.1 kHz Stereo Float32)
class WasapiAudioEngine {
public:
    using RenderCallback = std::function<void(const float* inStereo, float* outStereo, int frames, float sr)>;

    ~WasapiAudioEngine() { stop(); }

    bool start(RenderCallback cb) {
        stop();
        callback = std::move(cb);
        running.store(true);
        renderThread = std::thread([this]() { renderLoop(); });
        captureThread = std::thread([this]() { captureLoop(); });
        return true;
    }

    void stop() {
        running.store(false);
        if (renderThread.joinable()) renderThread.join();
        if (captureThread.joinable()) captureThread.join();
    }

    bool isCaptureActive() const { return captureActive.load(); }

private:
    static WAVEFORMATEXTENSIBLE makeStereoFloat44100() {
        WAVEFORMATEXTENSIBLE wf = {};
        wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        wf.Format.nChannels = 2;
        wf.Format.nSamplesPerSec = 44100;
        wf.Format.wBitsPerSample = 32;
        wf.Format.nBlockAlign = 8;
        wf.Format.nAvgBytesPerSec = 44100 * 8;
        wf.Format.cbSize = 22;
        wf.Samples.wValidBitsPerSample = 32;
        wf.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        static const GUID KSDATAFORMAT_SUBTYPE_IEEE_FLOAT_LOCAL =
            { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
        wf.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT_LOCAL;
        return wf;
    }

    void renderLoop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);

        IMMDeviceEnumerator* pEnum = nullptr;
        IMMDevice* pDev = nullptr;
        IAudioClient* pClient = nullptr;
        IAudioRenderClient* pRender = nullptr;
        HANDLE hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

        static const CLSID CLSID_MMDeviceEnumerator_L =
            { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };
        static const IID IID_IMMDeviceEnumerator_L =
            { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };
        static const IID IID_IAudioClient_L =
            { 0x1CB9AD4C, 0xDBFA, 0x4C32, { 0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2 } };
        static const IID IID_IAudioRenderClient_L =
            { 0xF294ACFC, 0x3146, 0x4483, { 0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2 } };

        HRESULT hr = CoCreateInstance(CLSID_MMDeviceEnumerator_L, nullptr, CLSCTX_ALL,
                                      IID_IMMDeviceEnumerator_L, (void**)&pEnum);
        if (SUCCEEDED(hr) && pEnum) {
            hr = pEnum->GetDefaultAudioEndpoint(eRender, eConsole, &pDev);
        }
        if (SUCCEEDED(hr) && pDev) {
            hr = pDev->Activate(IID_IAudioClient_L, CLSCTX_ALL, nullptr, (void**)&pClient);
        }
        if (SUCCEEDED(hr) && pClient) {
            WAVEFORMATEXTENSIBLE wf = makeStereoFloat44100();
            REFERENCE_TIME dur = 200000; // 20 ms shared-mode buffer (low latency & rock-solid!)
            DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                          AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                          AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
            hr = pClient->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, dur, 0, &wf.Format, nullptr);
            if (FAILED(hr)) {
                // Fallback without AUTOCONVERT if OS driver refuses
                hr = pClient->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, dur, 0, &wf.Format, nullptr);
            }
        }
        if (SUCCEEDED(hr) && pClient && hEvent) {
            pClient->SetEventHandle(hEvent);
            hr = pClient->GetService(IID_IAudioRenderClient_L, (void**)&pRender);
        }

        if (SUCCEEDED(hr) && pClient && pRender) {
            UINT32 bufFrames = 0;
            pClient->GetBufferSize(&bufFrames);
            std::vector<float> inTmp(bufFrames * 2, 0.0f);

            // Boost audio thread priority via MMCSS
            DWORD taskIdx = 0;
            HANDLE hTask = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);

            pClient->Start();
            while (running.load()) {
                DWORD wr = WaitForSingleObject(hEvent, 50);
                if (!running.load()) break;
                if (wr != WAIT_OBJECT_0 && wr != WAIT_TIMEOUT) break;

                UINT32 padding = 0;
                if (FAILED(pClient->GetCurrentPadding(&padding))) break;
                UINT32 avail = (bufFrames > padding) ? (bufFrames - padding) : 0;
                if (avail == 0) continue;

                BYTE* pData = nullptr;
                if (SUCCEEDED(pRender->GetBuffer(avail, &pData))) {
                    if (inTmp.size() < avail * 2) inTmp.resize(avail * 2);
                    captureRing.pop(inTmp.data(), avail);
                    if (callback) {
                        callback(captureActive.load() ? inTmp.data() : nullptr,
                                 reinterpret_cast<float*>(pData), (int)avail, 44100.0f);
                    } else {
                        std::memset(pData, 0, avail * 8);
                    }
                    pRender->ReleaseBuffer(avail, 0);
                }
            }
            pClient->Stop();
            if (hTask) AvRevertMmThreadCharacteristics(hTask);
        }

        if (pRender) pRender->Release();
        if (pClient) pClient->Release();
        if (pDev) pDev->Release();
        if (pEnum) pEnum->Release();
        if (hEvent) CloseHandle(hEvent);
        CoUninitialize();
    }

    void captureLoop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);

        IMMDeviceEnumerator* pEnum = nullptr;
        IMMDevice* pDev = nullptr;
        IAudioClient* pClient = nullptr;
        IAudioCaptureClient* pCap = nullptr;

        static const CLSID CLSID_MMDeviceEnumerator_L =
            { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };
        static const IID IID_IMMDeviceEnumerator_L =
            { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };
        static const IID IID_IAudioClient_L =
            { 0x1CB9AD4C, 0xDBFA, 0x4C32, { 0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2 } };
        static const IID IID_IAudioCaptureClient_L =
            { 0xC8ADBD64, 0xE71E, 0x48A0, { 0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17 } };

        HRESULT hr = CoCreateInstance(CLSID_MMDeviceEnumerator_L, nullptr, CLSCTX_ALL,
                                      IID_IMMDeviceEnumerator_L, (void**)&pEnum);
        if (SUCCEEDED(hr) && pEnum) {
            hr = pEnum->GetDefaultAudioEndpoint(eCapture, eConsole, &pDev);
        }
        if (SUCCEEDED(hr) && pDev) {
            hr = pDev->Activate(IID_IAudioClient_L, CLSCTX_ALL, nullptr, (void**)&pClient);
        }
        if (SUCCEEDED(hr) && pClient) {
            WAVEFORMATEXTENSIBLE wf = makeStereoFloat44100();
            DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
            hr = pClient->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 400000, 0, &wf.Format, nullptr);
        }
        if (SUCCEEDED(hr) && pClient) {
            hr = pClient->GetService(IID_IAudioCaptureClient_L, (void**)&pCap);
        }

        if (SUCCEEDED(hr) && pClient && pCap) {
            captureActive.store(true);
            pClient->Start();
            while (running.load()) {
                Sleep(8);
                UINT32 pktLen = 0;
                while (SUCCEEDED(pCap->GetNextPacketSize(&pktLen)) && pktLen > 0) {
                    BYTE* pData = nullptr;
                    UINT32 numFrames = 0;
                    DWORD flags = 0;
                    if (SUCCEEDED(pCap->GetBuffer(&pData, &numFrames, &flags, nullptr, nullptr))) {
                        if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && pData && numFrames > 0) {
                            captureRing.push(reinterpret_cast<const float*>(pData), numFrames);
                        }
                        pCap->ReleaseBuffer(numFrames);
                    }
                }
            }
            pClient->Stop();
            captureActive.store(false);
        }

        if (pCap) pCap->Release();
        if (pClient) pClient->Release();
        if (pDev) pDev->Release();
        if (pEnum) pEnum->Release();
        CoUninitialize();
    }

    RenderCallback callback;
    StereoRingBuffer captureRing;
    std::atomic<bool> running{false};
    std::atomic<bool> captureActive{false};
    std::thread renderThread;
    std::thread captureThread;
};

} // namespace su200
#endif
