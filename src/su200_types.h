#pragma once
#include <cstdint>
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>

namespace su200 {

constexpr int NUM_BANKS          = 3;       // A, B, C
constexpr int PADS_PER_BANK      = 8;       // 1..8
constexpr int TOTAL_PADS         = NUM_BANKS * PADS_PER_BANK; // 24 samples
constexpr int MAX_MONO_VOICES    = 6;       // 6 mono / 3 stereo
constexpr int SCRATCH_VOICES     = 4;       // drops to 4 when Scratch engaged
constexpr int FLASH_MEMORY_BYTES = 896 * 1024; // 896 KB authentic Flash memory
constexpr int HOST_SAMPLE_RATE   = 44100;

enum SampleGrade : int {
    GRADE_HI   = 0, // 44100 Hz   (42s mono / 21s stereo)
    GRADE_STD  = 1, // 22050 Hz   (83s mono / 41.5s stereo)
    GRADE_LONG = 2, // 11025 Hz   (166s mono / 83s stereo)
    GRADE_EXLG = 3  // 5512.5 Hz  (333s mono / 166.5s stereo)
};

inline float gradeSampleRate(SampleGrade g) {
    switch (g) {
        case GRADE_HI:   return 44100.0f;
        case GRADE_STD:  return 22050.0f;
        case GRADE_LONG: return 11025.0f;
        case GRADE_EXLG: return 5512.5f;
    }
    return 22050.0f;
}

inline const char* gradeName(SampleGrade g) {
    switch (g) {
        case GRADE_HI:   return "HI";
        case GRADE_STD:  return "STD";
        case GRADE_LONG: return "LONG";
        case GRADE_EXLG: return "EXLG";
    }
    return "STD";
}

enum EffectType : int {
    FX_NONE       = 0,
    FX_LOOP_REMIX = 1,
    FX_SLICE      = 2,
    FX_TECH_MOD   = 3,
    FX_DIST_LOFI  = 4,
    FX_DELAY      = 5,
    FX_FILTER     = 6
};

inline const char* effectName(EffectType e) {
    switch (e) {
        case FX_LOOP_REMIX: return "Remix";
        case FX_SLICE:      return "Slice";
        case FX_TECH_MOD:   return "TechMod";
        case FX_DIST_LOFI:  return "DistLoF";
        case FX_DELAY:      return "Delay";
        case FX_FILTER:     return "Filter";
        default:            return "FX Off";
    }
}

enum RecState : int {
    REC_IDLE     = 0,
    REC_STANDBY  = 1, // Choose pad, grade, mono/stereo, auto/manual
    REC_WAIT_TRG = 2, // Waiting for input level > REC TRGLVL (AUTO)
    REC_ACTIVE   = 3  // Actively recording audio or resampling
};

enum JobMode : int {
    JOB_NONE         = 0,
    JOB_MENU         = 1, // Pressing JOB shows "Job?" -> press Pad 1..8
    JOB_SCALE        = 2, // Pad 1: Play selected pad across pads 1-8 in major scale
    JOB_TIME_STRETCH = 3, // Pad 2: Permanent time-stretch slave pad to master pad BPM
    JOB_COPY         = 4, // Pad 3: Copy source pad to dest pad
    JOB_PAD_VOL      = 5, // Pad 4: Adjust pad volume 0..127
    JOB_CARD_SAVE    = 6, // Pad 5: Save bank / WAV to SmartMedia folder
    JOB_CARD_LOAD    = 7, // Pad 6: Load WAV / bank from SmartMedia folder
    JOB_CARD_DELETE  = 8, // Pad 7: Clear pad / bank
    JOB_MIDI         = 9  // Pad 8: MIDI Channel (1..16/OMNI) & Sync (Int/Ext)
};

enum TrimMode : int {
    TRIM_NONE  = 0,
    TRIM_START = 1,
    TRIM_END   = 2
};

struct SampleSlot {
    bool hasData      = false;
    bool stereo       = false;
    SampleGrade grade = GRADE_STD;
    float sampleRate  = 22050.0f;

    // Playback parameters (per-pad, non-destructive)
    bool gateMode     = false; // false = TRIGGER, true = GATE
    bool loopMode     = false; // false = ONE SHOT, true = LOOP
    bool reverseMode  = false; // false = NORMAL, true = REVERSE
    int  padVolume    = 100;   // 0..127 (default 100 = 0 dB)

    // Decoded PCM at native grade sample rate (interleaved stereo if stereo==true, else mono)
    std::vector<float> pcm;
    int numFrames     = 0;

    // Non-destructive trim points (in native frames)
    int startFrame    = 0;
    int endFrame      = 0;

    // Detected tempo / bar length for Loop-Track Play
    float detectedBpm = 120.0f;
    int   bars        = 1;     // 1 or 2 bars (4/4)

    // Authentic 4-bit ADPCM size in Flash memory (0.5 byte per sample * channels)
    int flashBytes    = 0;

    std::string label;

    int activeFrames() const {
        if (!hasData || numFrames <= 0) return 0;
        int s = std::clamp(startFrame, 0, numFrames - 1);
        int e = std::clamp(endFrame, s + 1, numFrames);
        return e - s;
    }

    float durationSec() const {
        int af = activeFrames();
        return (af > 0 && sampleRate > 0.0f) ? (float)af / sampleRate : 0.0f;
    }

    void recalculateBpm() {
        float dur = durationSec();
        if (dur <= 0.15f) {
            detectedBpm = 120.0f;
            bars = 1;
            return;
        }
        // SU200 assumes 1 bar (4 beats) or 2 bars (8 beats) in 4/4, targeting 70..160 BPM
        float bpm1 = (4.0f * 60.0f) / dur;
        float bpm2 = (8.0f * 60.0f) / dur;
        float bpm4 = (16.0f * 60.0f) / dur;
        if (bpm1 >= 70.0f && bpm1 <= 170.0f) {
            detectedBpm = bpm1;
            bars = 1;
        } else if (bpm2 >= 70.0f && bpm2 <= 170.0f) {
            detectedBpm = bpm2;
            bars = 2;
        } else if (bpm4 >= 70.0f && bpm4 <= 180.0f) {
            detectedBpm = bpm4;
            bars = 4;
        } else {
            detectedBpm = std::clamp(bpm1, 60.0f, 240.0f);
            bars = 1;
        }
    }

    void updateFlashBytes() {
        if (!hasData || numFrames <= 0) {
            flashBytes = 0;
            return;
        }
        int ch = stereo ? 2 : 1;
        // Yamaha SU200 uses 4-bit ADPCM compression (0.5 bytes/sample)
        flashBytes = (numFrames * ch + 1) / 2;
    }

    void clear() {
        hasData = false;
        stereo = false;
        pcm.clear();
        numFrames = 0;
        startFrame = 0;
        endFrame = 0;
        flashBytes = 0;
        label.clear();
    }
};

struct LcdSnapshot {
    bool stereo       = false;
    SampleGrade grade = GRADE_STD;
    bool micInput     = false; // false = LINE, true = MIC
    bool gateMode     = false; // false = TRG, true = GATE
    bool loopMode     = false; // false = 1SHOT, true = LOOP
    bool reverseMode  = false;
    bool recAuto      = true;  // AUTO vs MANUAL
    bool isRecording  = false;
    bool isResampling = false;
    bool midiSyncExt  = false;
    bool midiPulse    = false;
    bool loopTrackOn  = false;
    int  beatNumber   = 1;     // 1..4 beat indicator during Loop-Track Play
    float peakLevel   = 0.0f;  // 0..1
    float memUsedFrac = 0.0f;  // 0..1 of 896 KB
    char line1[16]    = "LoopTr  ";
    char line2[16]    = " 120 A-1";
};

inline std::string padCode(int padIdx) {
    int b = std::clamp(padIdx / PADS_PER_BANK, 0, NUM_BANKS - 1);
    int p = std::clamp(padIdx % PADS_PER_BANK, 0, PADS_PER_BANK - 1);
    char buf[8];
    buf[0] = (char)('A' + b);
    buf[1] = '-';
    buf[2] = (char)('1' + p);
    buf[3] = '\0';
    return std::string(buf);
}

} // namespace su200
