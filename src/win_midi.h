#pragma once
#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#include <functional>
#include <string>
#include <vector>

namespace su200 {

class WinMidiInput {
public:
    using MidiCallback = std::function<void(uint8_t status, uint8_t d1, uint8_t d2)>;

    ~WinMidiInput() { close(); }

    static std::vector<std::wstring> listDevices() {
        std::vector<std::wstring> devs;
        UINT count = midiInGetNumDevs();
        for (UINT i = 0; i < count; ++i) {
            MIDIINCAPSW caps = {};
            if (midiInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
                devs.emplace_back(caps.szPname);
            }
        }
        return devs;
    }

    bool open(UINT deviceIdx, MidiCallback cb) {
        close();
        if (deviceIdx >= midiInGetNumDevs()) return false;
        callback = std::move(cb);
        MMRESULT res = midiInOpen(&hMidi, deviceIdx, (DWORD_PTR)&WinMidiInput::midiProc,
                                  (DWORD_PTR)this, CALLBACK_FUNCTION);
        if (res != MMSYSERR_NOERROR) {
            hMidi = nullptr;
            return false;
        }
        currentDevice = (int)deviceIdx;
        midiInStart(hMidi);
        return true;
    }

    void close() {
        if (hMidi) {
            midiInStop(hMidi);
            midiInReset(hMidi);
            midiInClose(hMidi);
            hMidi = nullptr;
            currentDevice = -1;
        }
    }

    int activeDevice() const { return currentDevice; }

private:
    static void CALLBACK midiProc(HMIDIIN, UINT wMsg, DWORD_PTR dwInstance, DWORD_PTR dwParam1, DWORD_PTR) {
        if (wMsg != MIM_DATA) return;
        auto* self = reinterpret_cast<WinMidiInput*>(dwInstance);
        if (!self || !self->callback) return;
        uint8_t status = (uint8_t)(dwParam1 & 0xFF);
        uint8_t d1     = (uint8_t)((dwParam1 >> 8) & 0xFF);
        uint8_t d2     = (uint8_t)((dwParam1 >> 16) & 0xFF);
        self->callback(status, d1, d2);
    }

    HMIDIIN hMidi = nullptr;
    int currentDevice = -1;
    MidiCallback callback;
};

} // namespace su200
#endif
