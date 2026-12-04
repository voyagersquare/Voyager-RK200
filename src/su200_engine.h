#pragma once
#include "su200_types.h"
#include "su200_adpcm.h"
#include "su200_dsp.h"
#include "layout_coords.h"
#include <array>
#include <mutex>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <functional>

namespace su200 {

struct Voice {
    bool   active      = false;
    int    padIdx      = -1;
    double playPos     = 0.0;   // current frame in native sample frames (relative to 0..numFrames)
    float  velocity    = 1.0f;
    float  pitchRatio  = 1.0f;  // 1.0 = normal, >1 = higher (Scale mode)
    bool   isLoopTrack = false;
    bool   loopMuted   = false;
    bool   isScratch   = false;
    bool   gateHeld    = false;
    uint64_t triggerId = 0;

    // Granular / OLA time-stretch state
    double grainAStart = 0.0;
    double grainBStart = 0.0;
    double grainPhase  = 0.0;   // 0..1

    // Clickless fade-out when stolen or gated off
    bool   fadingOut   = false;
    float  fadeGain    = 1.0f;
};

class Su200Engine {
public:
    // Optional UI hooks for Windows file dialogs (JOB -> SAVE / LOAD)
    std::function<void(int padIdx)> onRequestSaveDialog;
    std::function<void(int padIdx)> onRequestLoadDialog;

    Su200Engine() {
        for (auto& p : pads) p.clear();
        selectedPad = 0;
        recalcFlashUsage();
    }

    void resetToFactoryDemo() {
        std::lock_guard<std::mutex> lock(mtx);
        stopAllVoices();
        for (auto& p : pads) p.clear();
        populateFactoryDemoBank(pads);
        currentBank = 0;
        pendingBank = -1;
        selectedPad = 0;
        activeEffect = FX_NONE;
        loopTrackPlay = false;
        scratchMode = false;
        timeMode = false;
        masterBpm = 120.0f;
        fx.reset();
        recalcFlashUsage();
        setStatus("DemoBank", "Loaded! ", 1400);
    }

    void clearAllBanks() {
        std::lock_guard<std::mutex> lock(mtx);
        stopAllVoices();
        for (auto& p : pads) p.clear();
        currentBank = 0;
        pendingBank = -1;
        selectedPad = 0;
        activeEffect = FX_NONE;
        loopTrackPlay = false;
        scratchMode = false;
        timeMode = false;
        fx.reset();
        recalcFlashUsage();
        setStatus("NewProj ", "Cleared ", 1400);
    }

    void clearCurrentBank() {
        std::lock_guard<std::mutex> lock(mtx);
        stopAllVoices();
        for (int p = 0; p < PADS_PER_BANK; ++p)
            pads[currentBank * PADS_PER_BANK + p].clear();
        recalcFlashUsage();
        char b2[16];
        std::snprintf(b2, sizeof(b2), "Bank %c  ", (char)('A' + currentBank));
        setStatus("Cleared ", b2, 1200);
    }

    int exportCurrentBankToWavs(const std::string& folderPath) {
        std::lock_guard<std::mutex> lock(mtx);
        int count = 0;
        for (int p = 0; p < PADS_PER_BANK; ++p) {
            int idx = currentBank * PADS_PER_BANK + p;
            if (!pads[idx].hasData) continue;
            std::string fname = folderPath + "/RK200_" + padCode(idx) + ".wav";
            if (saveWavFile(fname, pads[idx])) ++count;
        }
        char b2[16];
        std::snprintf(b2, sizeof(b2), "%d WAVs  ", count);
        setStatus("Export  ", b2, 1500);
        return count;
    }

    void setMidiChannel(int ch) {
        std::lock_guard<std::mutex> lock(mtx);
        midiChannel = std::clamp(ch, 0, 16);
        showMidiLcd();
        statusHoldMs = 1200;
    }
    int getMidiChannel() const { std::lock_guard<std::mutex> lock(mtx); return midiChannel; }

    void setMidiSyncExt(bool ext) {
        std::lock_guard<std::mutex> lock(mtx);
        midiSyncExt = ext;
        showMidiLcd();
        statusHoldMs = 1200;
    }
    bool isMidiSyncExt() const { std::lock_guard<std::mutex> lock(mtx); return midiSyncExt; }

    void setDefaultRecGrade(SampleGrade g) {
        std::lock_guard<std::mutex> lock(mtx);
        recGrade = g;
        setStatus("Grade   ", gradeName(g), 1000);
    }
    SampleGrade getDefaultRecGrade() const { std::lock_guard<std::mutex> lock(mtx); return recGrade; }

    // -----------------------------------------------------------------------
    // Real-time Audio Callback (called from ASIO/WASAPI thread or offline test)
    // inInterleaved may be nullptr if no capture device is active.
    // -----------------------------------------------------------------------
    void processAudioBlock(const float* inInterleaved, float* outInterleaved, int numFrames, float hostSr) {
        std::lock_guard<std::mutex> lock(mtx);
        if (hostSr <= 0.0f) hostSr = (float)HOST_SAMPLE_RATE;
        lastHostSr = hostSr;

        // Smooth master volume & effect knobs to eliminate zipper noise
        float targetVol = knobVolume;
        float targetFx1 = knobFx1;
        float targetFx2 = ribbonModActive ? ribbonFxVal : knobFx2;

        // Advance master clock
        float effBpm = std::clamp(masterBpm, 60.0f, 240.0f);
        double beatsPerSample = (double)effBpm / (60.0 * (double)hostSr);

        // Scratch platter physics (smoothly tracks ribbon drag & decays on release)
        if (scratchMode && activeScratchVoice() >= 0) {
            if (ribbonTouching) {
                float targetVel = (ribbonPos - prevRibbonPos) * 42.0f;
                scratchVel += 0.35f * (targetVel - scratchVel);
                prevRibbonPos = ribbonPos;
            } else {
                // Slipmat returns smoothly to normal forward speed or stops
                scratchVel *= 0.92f;
            }
        } else {
            scratchVel = 0.0f;
        }

        float blockPeak = 0.0f;

        for (int n = 0; n < numFrames; ++n) {
            smoothVol += 0.004f * (targetVol - smoothVol);
            smoothFx1 += 0.004f * (targetFx1 - smoothFx1);
            smoothFx2 += 0.004f * (targetFx2 - smoothFx2);

            float inL = 0.0f, inR = 0.0f;
            if (inInterleaved) {
                inL = inInterleaved[n * 2];
                inR = inInterleaved[n * 2 + 1];
            }
            float inPeak = std::max(std::abs(inL), std::abs(inR));
            blockPeak = std::max(blockPeak, inPeak);

            // Advance bar phase (0..4 beats)
            double prevBarBeat = masterBeatPhase;
            masterBeatPhase += beatsPerSample;
            if (masterBeatPhase >= 4.0) {
                masterBeatPhase -= 4.0;
                // Handle queued bank switch in Loop-Track Play at bar boundary!
                if (loopTrackPlay && pendingBank >= 0) {
                    currentBank = pendingBank;
                    pendingBank = -1;
                    startLoopTrackForBank(currentBank);
                }
            }
            (void)prevBarBeat;

            // Mix voices into dry bus and FX bus (SU200 applies 1 FX to selectedPad OR Audio In)
            float dryL = 0.0f, dryR = 0.0f;
            float fxInL = 0.0f, fxInR = 0.0f;

            for (auto& v : voices) {
                if (!v.active || v.padIdx < 0 || v.padIdx >= TOTAL_PADS) continue;
                const SampleSlot& slot = pads[v.padIdx];
                if (!slot.hasData || slot.activeFrames() <= 0) {
                    v.active = false;
                    continue;
                }

                float sL = 0.0f, sR = 0.0f;
                sampleVoice(v, slot, hostSr, effBpm, sL, sR);

                if (v.fadingOut) {
                    v.fadeGain -= 1.0f / (0.003f * hostSr);
                    if (v.fadeGain <= 0.0f) {
                        v.active = false;
                        v.fadingOut = false;
                        continue;
                    }
                    sL *= v.fadeGain;
                    sR *= v.fadeGain;
                }

                float gain = (slot.padVolume / 100.0f) * v.velocity;
                if (v.isLoopTrack && v.loopMuted) gain = 0.0f;

                sL *= gain;
                sR *= gain;

                bool routeToFx = (activeEffect != FX_NONE) && !audioInFxTarget && (v.padIdx == selectedPad);
                if (routeToFx) {
                    fxInL += sL;
                    fxInR += sR;
                } else {
                    dryL += sL;
                    dryR += sR;
                }
            }

            // Live AUDIO IN monitoring & optional FX routing
            if (audioInEnabled) {
                bool audioInToFx = (activeEffect != FX_NONE) && audioInFxTarget &&
                                   (activeEffect == FX_TECH_MOD || activeEffect == FX_DIST_LOFI ||
                                    activeEffect == FX_DELAY || activeEffect == FX_FILTER);
                if (audioInToFx) {
                    fxInL += inL;
                    fxInR += inR;
                } else {
                    dryL += inL;
                    dryR += inR;
                }
            }

            // Apply single Yamaha SU200 DSP effect processor
            if (activeEffect != FX_NONE) {
                fx.process(fxInL, fxInR, activeEffect, smoothFx1, smoothFx2, effBpm, masterBeatPhase, hostSr);
            }

            float mixL = dryL + fxInL;
            float mixR = dryR + fxInR;

            // Handle Recording / Resampling
            if (recState == REC_WAIT_TRG) {
                float trigThresh = 0.02f + knobFx2 * 0.65f; // REC TRGLVL
                float sigPeak = resampling ? std::max(std::abs(mixL), std::abs(mixR)) : inPeak;
                if (sigPeak >= trigThresh) {
                    recState = REC_ACTIVE;
                    recBuffer.clear();
                    setStatus("Rec...  ", padCode(recTargetPad).c_str());
                }
            }
            if (recState == REC_ACTIVE) {
                float rL = resampling ? mixL : inL;
                float rR = resampling ? mixR : inR;
                recBuffer.push_back(rL);
                recBuffer.push_back(rR);
                // Enforce hardware 896 KB flash memory limit!
                int maxFrames = computeMaxRecFrames(recTargetPad, recStereo, recGrade, hostSr);
                if ((int)(recBuffer.size() / 2) >= maxFrames) {
                    finishRecordingLocked(hostSr);
                }
            }

            // Master output volume & gentle soft-limiter
            float volGain = smoothVol * 1.15f;
            float outL = std::tanh(mixL * volGain);
            float outR = std::tanh(mixR * volGain);
            outInterleaved[n * 2]     = outL;
            outInterleaved[n * 2 + 1] = outR;

            blockPeak = std::max(blockPeak, std::max(std::abs(outL), std::abs(outR)));
        }

        // Decay peak meter smoothly
        meterPeak = std::max(blockPeak, meterPeak * 0.86f);
        if (midiPulseFrames > 0) midiPulseFrames = std::max(0, midiPulseFrames - numFrames);
        if (statusHoldMs > 0) {
            statusHoldMs -= (int)(1000.0f * numFrames / hostSr);
            if (statusHoldMs < 0) statusHoldMs = 0;
        }
    }

    // -----------------------------------------------------------------------
    // Front-Panel Button Actions (matching exact SU200 ControlId enum!)
    // -----------------------------------------------------------------------
    void onControlDown(int ctrlId) {
        std::lock_guard<std::mutex> lock(mtx);
        using namespace su200_ui;

        // Clear any pending delete confirmation if another button pressed
        if (confirmPending != CONFIRM_NONE && ctrlId != BTN_INC_YES && ctrlId != BTN_DEC_NO && ctrlId != BTN_EXIT) {
            confirmPending = CONFIRM_NONE;
        }

        switch (ctrlId) {
            // --- 6 Effects ---
            case BTN_FX_LOOP_REMIX: toggleEffect(FX_LOOP_REMIX); break;
            case BTN_FX_SLICE:      toggleEffect(FX_SLICE);      break;
            case BTN_FX_TECH_MOD:   toggleEffect(FX_TECH_MOD);   break;
            case BTN_FX_DIST_LOFI:  toggleEffect(FX_DIST_LOFI);  break;
            case BTN_FX_DELAY:      toggleEffect(FX_DELAY);      break;
            case BTN_FX_FILTER:     toggleEffect(FX_FILTER);     break;

            // --- JOB / EXIT / -1/NO / +1/YES ---
            case BTN_JOB:
                if (jobMode == JOB_NONE) {
                    jobMode = JOB_MENU;
                    jobStep = 0;
                    setStatus("Job?    ", "Pad 1-8 ", 0);
                } else {
                    exitModes();
                }
                break;

            case BTN_EXIT:
                exitModes();
                break;

            case BTN_DEC_NO:
                handleIncDec(-1);
                break;

            case BTN_INC_YES:
                handleIncDec(+1);
                break;

            case BTN_SCRATCH:
                scratchMode = !scratchMode;
                if (scratchMode) {
                    timeMode = false;
                    enforceVoiceLimit();
                    setStatus("Scratch ", padCode(selectedPad).c_str(), 1200);
                } else {
                    setStatus("Scr Off ", padCode(selectedPad).c_str(), 900);
                }
                break;

            // --- Banks A / B / C ---
            case BTN_BANK_A: selectBank(0); break;
            case BTN_BANK_B: selectBank(1); break;
            case BTN_BANK_C: selectBank(2); break;

            // --- LOOP TR PLAY ---
            case BTN_LOOP_TR_PLAY:
                if (recState != REC_IDLE) break;
                loopTrackPlay = !loopTrackPlay;
                if (loopTrackPlay) {
                    jobMode = JOB_NONE;
                    masterBeatPhase = 0.0;
                    pendingBank = -1;
                    startLoopTrackForBank(currentBank);
                } else {
                    stopAllVoices();
                    setStatus("PadPlay ", padCode(selectedPad).c_str(), 1000);
                }
                break;

            // --- RESMPL / REC / START STOP ---
            case BTN_RESMPL:
                if (recState == REC_IDLE) {
                    resampling = true;
                    recStereo = false; // Authentic SU200 resamples in mono STD by default (user can toggle!)
                    recGrade = GRADE_STD;
                    recState = REC_STANDBY;
                    recTargetPad = findFirstEmptyPadInBank(currentBank);
                    setStatus("Resmpl? ", padCode(recTargetPad).c_str(), 0);
                } else {
                    cancelRecording();
                }
                break;

            case BTN_REC:
                if (recState == REC_IDLE) {
                    resampling = false;
                    recState = REC_STANDBY;
                    recTargetPad = findFirstEmptyPadInBank(currentBank);
                    setStatus("RecPad? ", padCode(recTargetPad).c_str(), 0);
                } else {
                    cancelRecording();
                }
                break;

            case BTN_START_STOP:
                handleStartStop();
                break;

            // --- Row 3: HOLD, GATE/TRIG, 1SHOT/LOOP, NORM/REV, START/END/CLEAR, DEL/EXT, TIME, TAP ---
            case BTN_HOLD:
                holdPressed = true;
                break;

            case BTN_GATE_TRIG:
                if (recState == REC_STANDBY) {
                    recStereo = !recStereo;
                    setStatus(recStereo ? "STEREO  " : "MONO    ", padCode(recTargetPad).c_str(), 1200);
                } else if (pads[selectedPad].hasData) {
                    pads[selectedPad].gateMode = !pads[selectedPad].gateMode;
                    setStatus(pads[selectedPad].gateMode ? "GATE    " : "TRIGGER ", padCode(selectedPad).c_str(), 900);
                }
                break;

            case BTN_ONESHOT_LOOP:
                if (recState == REC_STANDBY) {
                    recGrade = (SampleGrade)(((int)recGrade + 1) % 4);
                    setStatus("Grade   ", gradeName(recGrade), 1200);
                } else if (pads[selectedPad].hasData) {
                    pads[selectedPad].loopMode = !pads[selectedPad].loopMode;
                    setStatus(pads[selectedPad].loopMode ? "LOOP    " : "1SHOT   ", padCode(selectedPad).c_str(), 900);
                }
                break;

            case BTN_NORM_REV:
                if (pads[selectedPad].hasData) {
                    pads[selectedPad].reverseMode = !pads[selectedPad].reverseMode;
                    setStatus(pads[selectedPad].reverseMode ? "REVERSE " : "NORMAL  ", padCode(selectedPad).c_str(), 900);
                }
                break;

            case BTN_START_PT:
                handleTrimButton(TRIM_START);
                break;

            case BTN_END_PT:
                handleTrimButton(TRIM_END);
                break;

            case BTN_PT_CLEAR:
                if (pads[selectedPad].hasData) {
                    pads[selectedPad].startFrame = 0;
                    pads[selectedPad].endFrame = pads[selectedPad].numFrames;
                    pads[selectedPad].recalculateBpm();
                    trimMode = TRIM_NONE;
                    setStatus("PtClear ", padCode(selectedPad).c_str(), 1100);
                }
                break;

            case BTN_DEL_EXTRACT:
                if (pads[selectedPad].hasData) {
                    auto& s = pads[selectedPad];
                    if (s.startFrame > 0 || s.endFrame < s.numFrames) {
                        confirmPending = CONFIRM_EXTRACT;
                        setStatus("Extract?", "YES / NO", 0);
                    } else {
                        confirmPending = CONFIRM_DELETE;
                        setStatus("Delete? ", padCode(selectedPad).c_str(), 0);
                    }
                }
                break;

            case BTN_TIME:
                timeMode = !timeMode;
                if (timeMode) {
                    scratchMode = false;
                    setStatus("TimeFX  ", "Ribbon  ", 1200);
                } else {
                    realtimeTimeRatio = 1.0f;
                    setStatus("TimeOff ", padCode(selectedPad).c_str(), 800);
                }
                break;

            case BTN_TAP:
                handleTapTempo();
                break;

            // --- Pads 1..8 ---
            case BTN_PAD_1: case BTN_PAD_2: case BTN_PAD_3: case BTN_PAD_4:
            case BTN_PAD_5: case BTN_PAD_6: case BTN_PAD_7: case BTN_PAD_8:
                handlePadDown(ctrlId - BTN_PAD_1);
                break;

            case BTN_AUDIO_IN:
                if (holdPressed) {
                    audioInFxTarget = true;
                    setStatus("FX->In  ", "AUDIO IN", 1200);
                } else {
                    audioInEnabled = !audioInEnabled;
                    if (audioInEnabled) audioInFxTarget = true;
                    setStatus(audioInEnabled ? "AudioIn " : "In Mute ", audioInEnabled ? "ON      " : "OFF     ", 1000);
                }
                break;
        }
    }

    void onControlUp(int ctrlId) {
        std::lock_guard<std::mutex> lock(mtx);
        using namespace su200_ui;
        if (ctrlId == BTN_HOLD) {
            holdPressed = false;
            return;
        }
        if (ctrlId >= BTN_PAD_1 && ctrlId <= BTN_PAD_8) {
            int localPad = ctrlId - BTN_PAD_1;
            int padIdx = currentBank * PADS_PER_BANK + localPad;
            if (jobMode == JOB_SCALE) {
                releaseVoiceForPad(scaleSourcePad, true);
            } else {
                releaseVoiceForPad(padIdx, false);
            }
        }
    }

    // -----------------------------------------------------------------------
    // Knobs & Ribbon Controller
    // -----------------------------------------------------------------------
    void setKnob(int knobId, float norm01) {
        std::lock_guard<std::mutex> lock(mtx);
        norm01 = std::clamp(norm01, 0.0f, 1.0f);
        if (knobId == su200_ui::KNOB_VOLUME) {
            knobVolume = norm01;
        } else if (knobId == su200_ui::KNOB_FX1) {
            float delta = norm01 - knobFx1;
            knobFx1 = norm01;
            // Knob 1 also acts as DATA dial for Trim, Pad Vol, and MIDI setup!
            if (trimMode != TRIM_NONE && pads[selectedPad].hasData) {
                adjustTrimByKnob(norm01);
            } else if (jobMode == JOB_PAD_VOL) {
                pads[selectedPad].padVolume = (int)std::round(norm01 * 127.0f);
                char b2[16];
                std::snprintf(b2, sizeof(b2), "Vol %3d ", pads[selectedPad].padVolume);
                setStatus("PadVol  ", b2, 800);
            } else if (activeEffect != FX_NONE) {
                char b2[16];
                std::snprintf(b2, sizeof(b2), "K1 %3d%% ", (int)(norm01 * 100));
                setStatus(effectName(activeEffect), b2, 700);
            }
            (void)delta;
        } else if (knobId == su200_ui::KNOB_FX2) {
            knobFx2 = norm01;
            if (recState == REC_STANDBY || recState == REC_WAIT_TRG) {
                char b2[16];
                std::snprintf(b2, sizeof(b2), "Trg %3d ", (int)(norm01 * 99));
                setStatus("RecTrgLv", b2, 800);
            } else if (activeEffect != FX_NONE) {
                char b2[16];
                std::snprintf(b2, sizeof(b2), "K2 %3d%% ", (int)(norm01 * 100));
                setStatus(effectName(activeEffect), b2, 700);
            }
        }
    }

    float getKnob(int knobId) const {
        std::lock_guard<std::mutex> lock(mtx);
        if (knobId == su200_ui::KNOB_VOLUME) return knobVolume;
        if (knobId == su200_ui::KNOB_FX1)    return knobFx1;
        return knobFx2;
    }

    void onRibbonDown(float pos01) {
        std::lock_guard<std::mutex> lock(mtx);
        pos01 = std::clamp(pos01, 0.0f, 1.0f);
        ribbonTouching = true;
        ribbonPos = pos01;
        prevRibbonPos = pos01;

        if (scratchMode) {
            // Ensure selected pad has an active scratch voice!
            int vi = activeScratchVoice();
            if (vi < 0 && pads[selectedPad].hasData) {
                triggerPadLocked(selectedPad, 1.0f, 1.0f, true);
            }
        } else if (timeMode) {
            realtimeTimeRatio = 0.5f + pos01 * 1.5f; // 0.5x .. 2.0x
            char b2[16];
            std::snprintf(b2, sizeof(b2), "x%0.2f   ", realtimeTimeRatio);
            setStatus("TimeStr ", b2, 700);
        } else if (activeEffect != FX_NONE) {
            ribbonModActive = true;
            ribbonFxVal = pos01;
        }
    }

    void onRibbonMove(float pos01) {
        std::lock_guard<std::mutex> lock(mtx);
        if (!ribbonTouching) return;
        pos01 = std::clamp(pos01, 0.0f, 1.0f);
        ribbonPos = pos01;

        if (timeMode) {
            realtimeTimeRatio = 0.5f + pos01 * 1.5f;
        } else if (!scratchMode && activeEffect != FX_NONE) {
            ribbonModActive = true;
            ribbonFxVal = pos01;
        }
    }

    void onRibbonUp() {
        std::lock_guard<std::mutex> lock(mtx);
        ribbonTouching = false;
        ribbonModActive = false;
        if (timeMode) {
            realtimeTimeRatio = 1.0f;
        }
    }

    // -----------------------------------------------------------------------
    // MIDI In Handler (WinMM callback)
    // -----------------------------------------------------------------------
    void handleMidiMessage(uint8_t status, uint8_t data1, uint8_t data2) {
        std::lock_guard<std::mutex> lock(mtx);

        // System Real-Time Messages (MIDI Clock / Start / Stop)
        if (status == 0xF8) {
            midiPulseFrames = HOST_SAMPLE_RATE / 15;
            if (midiSyncExt) {
                auto now = std::chrono::steady_clock::now();
                if (hasLastMidiClock) {
                    double dt = std::chrono::duration<double>(now - lastMidiClock).count();
                    if (dt > 0.002 && dt < 0.2) {
                        float bpm = (float)(60.0 / (dt * 24.0));
                        masterBpm = std::clamp(masterBpm * 0.85f + bpm * 0.15f, 60.0f, 240.0f);
                    }
                }
                lastMidiClock = now;
                hasLastMidiClock = true;
            }
            return;
        }
        if (status == 0xFA || status == 0xFB) { // Start / Continue
            if (midiSyncExt) {
                loopTrackPlay = true;
                masterBeatPhase = 0.0;
                startLoopTrackForBank(currentBank);
            }
            return;
        }
        if (status == 0xFC) { // Stop
            if (midiSyncExt) {
                loopTrackPlay = false;
                stopAllVoices();
            }
            return;
        }

        // Channel Voice Messages
        uint8_t type = status & 0xF0;
        int ch = (status & 0x0F) + 1; // 1..16
        if (midiChannel != 0 && ch != midiChannel) return; // 0 = OMNI

        // Map 24 white keys starting at C1 (MIDI 36) to 24 pads across Banks A/B/C!
        static constexpr int WHITE_NOTES[24] = {
            36, 38, 40, 41, 43, 45, 47, 48, // Bank A: C1..C2
            50, 52, 53, 55, 57, 59, 60, 62, // Bank B: D2..D3
            64, 65, 67, 69, 71, 72, 74, 76  // Bank C: E3..E4
        };

        int padIdx = -1;
        for (int i = 0; i < 24; ++i) {
            if (WHITE_NOTES[i] == data1) { padIdx = i; break; }
        }
        if (padIdx < 0) return;

        if (type == 0x90 && data2 > 0) {
            midiPulseFrames = HOST_SAMPLE_RATE / 10;
            float vel = std::clamp(data2 / 127.0f, 0.1f, 1.0f);
            if (loopTrackPlay) {
                // Only toggle pads in active bank during Loop-Track Play
                if (padIdx / PADS_PER_BANK == currentBank) {
                    toggleLoopMute(padIdx);
                }
            } else {
                selectedPad = padIdx;
                audioInFxTarget = false;
                triggerPadLocked(padIdx, vel, 1.0f, false);
            }
        } else if (type == 0x80 || (type == 0x90 && data2 == 0)) {
            releaseVoiceForPad(padIdx, false);
        }
    }

    // -----------------------------------------------------------------------
    // WAV Import / Export & Non-Volatile Flash Memory Persistence
    // -----------------------------------------------------------------------
    bool importWavToPad(int padIdx, const std::string& path, SampleGrade grade = GRADE_STD) {
        std::vector<float> pcm;
        int frames = 0, ch = 1;
        float sr = 44100.0f;
        if (!loadWavFile(path, pcm, frames, ch, sr)) {
            std::lock_guard<std::mutex> lock(mtx);
            setStatus("Err WAV ", "LoadFail", 1800);
            return false;
        }

        std::lock_guard<std::mutex> lock(mtx);
        padIdx = std::clamp(padIdx, 0, TOTAL_PADS - 1);
        SampleSlot temp;
        bool wantStereo = (ch >= 2);
        resampleToGrade(pcm.data(), frames, ch, sr, grade, wantStereo, true, temp);

        // If exceeds remaining 896 KB flash memory, automatically step down grade or mono like a smart helper!
        int usedOther = totalFlashBytesUsed() - pads[padIdx].flashBytes;
        while (usedOther + temp.flashBytes > FLASH_MEMORY_BYTES && (wantStereo || grade < GRADE_EXLG)) {
            if (wantStereo) wantStereo = false;
            else grade = (SampleGrade)((int)grade + 1);
            resampleToGrade(pcm.data(), frames, ch, sr, grade, wantStereo, true, temp);
        }
        if (usedOther + temp.flashBytes > FLASH_MEMORY_BYTES) {
            // Trim to fit remaining flash
            int availBytes = std::max(1024, FLASH_MEMORY_BYTES - usedOther);
            int maxF = (availBytes * 2) / (wantStereo ? 2 : 1);
            if (maxF < temp.numFrames) {
                temp.numFrames = maxF;
                temp.endFrame = maxF;
                temp.pcm.resize((size_t)maxF * (wantStereo ? 2 : 1));
                temp.recalculateBpm();
                temp.updateFlashBytes();
            }
        }

        // Extract 6-char display filename (just like authentic SU200 WAV card loading!)
        size_t sl = path.find_last_of("/\\");
        std::string base = (sl == std::string::npos) ? path : path.substr(sl + 1);
        size_t dot = base.find_last_of('.');
        if (dot != std::string::npos) base = base.substr(0, dot);
        if (base.size() > 6) base = base.substr(0, 6);
        temp.label = base;
        temp.loopMode = false;
        temp.gateMode = false;
        temp.padVolume = 100;

        pads[padIdx] = std::move(temp);
        selectedPad = padIdx;
        recalcFlashUsage();
        setStatus("Loaded  ", base.c_str(), 1800);
        return true;
    }

    bool exportPadToWav(int padIdx, const std::string& path) {
        std::lock_guard<std::mutex> lock(mtx);
        padIdx = std::clamp(padIdx, 0, TOTAL_PADS - 1);
        bool ok = saveWavFile(path, pads[padIdx]);
        setStatus(ok ? "Saved!  " : "SaveErr ", padCode(padIdx).c_str(), 1500);
        return ok;
    }

    bool saveFlashMemory(const std::string& path) const {
        std::lock_guard<std::mutex> lock(mtx);
        FILE* f = openFileUtf8(path, true);
        if (!f) return false;
        const char magic[4] = { 'S', 'U', '2', 'F' };
        uint32_t ver = 1;
        std::fwrite(magic, 1, 4, f);
        std::fwrite(&ver, 4, 1, f);
        std::fwrite(&masterBpm, 4, 1, f);
        for (int i = 0; i < TOTAL_PADS; ++i) {
            const auto& s = pads[i];
            uint8_t flags = (s.hasData ? 1 : 0) | (s.stereo ? 2 : 0) | (s.gateMode ? 4 : 0)
                          | (s.loopMode ? 8 : 0) | (s.reverseMode ? 16 : 0);
            uint8_t gr = (uint8_t)s.grade;
            uint8_t vol = (uint8_t)s.padVolume;
            std::fwrite(&flags, 1, 1, f);
            std::fwrite(&gr, 1, 1, f);
            std::fwrite(&vol, 1, 1, f);
            char lbl[8] = {};
            std::strncpy(lbl, s.label.c_str(), 7);
            std::fwrite(lbl, 1, 8, f);
            int32_t nf = s.numFrames, sf = s.startFrame, ef = s.endFrame;
            std::fwrite(&nf, 4, 1, f);
            std::fwrite(&sf, 4, 1, f);
            std::fwrite(&ef, 4, 1, f);
            if (s.hasData && s.numFrames > 0) {
                auto enc = AdpcmCodec::encode(s.pcm.data(), s.pcm.size());
                uint32_t encBytes = (uint32_t)enc.size();
                std::fwrite(&encBytes, 4, 1, f);
                std::fwrite(enc.data(), 1, encBytes, f);
            }
        }
        bool ok = (std::ferror(f) == 0);
        std::fclose(f);
        return ok;
    }

    bool loadFlashMemory(const std::string& path) {
        FILE* f = openFileUtf8(path, false);
        if (!f) return false;
        char magic[4] = {};
        uint32_t ver = 0;
        if (std::fread(magic, 1, 4, f) != 4 || std::fread(&ver, 4, 1, f) != 1 ||
            std::memcmp(magic, "SU2F", 4) != 0 || ver != 1) {
            std::fclose(f);
            return false;
        }

        std::lock_guard<std::mutex> lock(mtx);
        stopAllVoices();
        if (std::fread(&masterBpm, 4, 1, f) != 1) {
            std::fclose(f);
            return false;
        }
        masterBpm = std::clamp(masterBpm, 60.0f, 240.0f);
        for (int i = 0; i < TOTAL_PADS; ++i) {
            auto& s = pads[i];
            s.clear();
            uint8_t flags = 0, gr = 1, vol = 100;
            char lbl[8] = {};
            int32_t nf = 0, sf = 0, ef = 0;
            if (std::fread(&flags, 1, 1, f) != 1 ||
                std::fread(&gr, 1, 1, f) != 1 ||
                std::fread(&vol, 1, 1, f) != 1 ||
                std::fread(lbl, 1, 8, f) != 8 ||
                std::fread(&nf, 4, 1, f) != 1 ||
                std::fread(&sf, 4, 1, f) != 1 ||
                std::fread(&ef, 4, 1, f) != 1) {
                break;
            }
            s.hasData = (flags & 1) != 0;
            s.stereo = (flags & 2) != 0;
            s.gateMode = (flags & 4) != 0;
            s.loopMode = (flags & 8) != 0;
            s.reverseMode = (flags & 16) != 0;
            s.grade = (SampleGrade)std::clamp((int)gr, 0, 3);
            s.sampleRate = gradeSampleRate(s.grade);
            s.padVolume = vol;
            s.label = lbl;
            s.numFrames = nf;
            s.startFrame = sf;
            s.endFrame = ef;
            if (s.hasData && nf > 0) {
                uint32_t encBytes = 0;
                if (std::fread(&encBytes, 4, 1, f) != 1 || encBytes > 16 * 1024 * 1024) break;
                std::vector<uint8_t> enc(encBytes);
                if (std::fread(enc.data(), 1, encBytes, f) != encBytes) break;
                size_t totalSamp = (size_t)nf * (s.stereo ? 2 : 1);
                s.pcm = AdpcmCodec::decode(enc.data(), totalSamp);
                s.recalculateBpm();
                s.updateFlashBytes();
            }
        }
        std::fclose(f);
        recalcFlashUsage();
        return true;
    }

    // -----------------------------------------------------------------------
    // UI State Queries (single-lock snapshot for glitch-free ASIO/WASAPI audio!)
    // -----------------------------------------------------------------------
    struct UiSnapshot {
        std::array<bool, su200_ui::BTN_COUNT> lit{};
        std::array<float, su200_ui::KNOB_COUNT> knobs{};
        bool ribbonTouching = false;
        float ribbonPos = 0.5f;
        LcdSnapshot lcd;
    };

    UiSnapshot getUiSnapshot() const {
        std::lock_guard<std::mutex> lock(mtx);
        UiSnapshot snap;
        for (int i = 0; i < su200_ui::BTN_COUNT; ++i) {
            snap.lit[i] = isControlLitUnlocked(i);
        }
        snap.knobs[su200_ui::KNOB_VOLUME] = knobVolume;
        snap.knobs[su200_ui::KNOB_FX1]    = knobFx1;
        snap.knobs[su200_ui::KNOB_FX2]    = knobFx2;
        snap.ribbonTouching = ribbonTouching;
        snap.ribbonPos      = ribbonPos;
        snap.lcd            = getLcdSnapshotUnlocked();
        return snap;
    }

    bool isControlLit(int ctrlId) const {
        std::lock_guard<std::mutex> lock(mtx);
        return isControlLitUnlocked(ctrlId);
    }

    LcdSnapshot getLcdSnapshot() const {
        std::lock_guard<std::mutex> lock(mtx);
        return getLcdSnapshotUnlocked();
    }

    int getSelectedPad() const { std::lock_guard<std::mutex> lock(mtx); return selectedPad; }
    int getCurrentBank() const { std::lock_guard<std::mutex> lock(mtx); return currentBank; }
    int getFlashBytesUsed() const { std::lock_guard<std::mutex> lock(mtx); return cachedFlashBytes; }
    float getMasterBpm() const { std::lock_guard<std::mutex> lock(mtx); return masterBpm; }
    float getRibbonPos() const { std::lock_guard<std::mutex> lock(mtx); return ribbonPos; }
    bool isRibbonTouching() const { std::lock_guard<std::mutex> lock(mtx); return ribbonTouching; }
    void setMicInputActive(bool mic) { std::lock_guard<std::mutex> lock(mtx); micMode = mic; }
    const SampleSlot& getPadSlotCopy(int idx) const { return pads[std::clamp(idx, 0, TOTAL_PADS - 1)]; }

private:
    bool isControlLitUnlocked(int ctrlId) const {
        using namespace su200_ui;
        switch (ctrlId) {
            case BTN_FX_LOOP_REMIX: return activeEffect == FX_LOOP_REMIX;
            case BTN_FX_SLICE:      return activeEffect == FX_SLICE;
            case BTN_FX_TECH_MOD:   return activeEffect == FX_TECH_MOD;
            case BTN_FX_DIST_LOFI:  return activeEffect == FX_DIST_LOFI;
            case BTN_FX_DELAY:      return activeEffect == FX_DELAY;
            case BTN_FX_FILTER:     return activeEffect == FX_FILTER;
            case BTN_JOB:           return jobMode != JOB_NONE;
            case BTN_SCRATCH:       return scratchMode;
            case BTN_BANK_A:        return currentBank == 0 || pendingBank == 0;
            case BTN_BANK_B:        return currentBank == 1 || pendingBank == 1;
            case BTN_BANK_C:        return currentBank == 2 || pendingBank == 2;
            case BTN_LOOP_TR_PLAY:  return loopTrackPlay;
            case BTN_RESMPL:        return resampling && recState != REC_IDLE;
            case BTN_REC:           return recState != REC_IDLE;
            case BTN_START_STOP:    return recState == REC_ACTIVE || loopTrackPlay;
            case BTN_HOLD:          return holdPressed;
            case BTN_GATE_TRIG:     return pads[selectedPad].gateMode;
            case BTN_ONESHOT_LOOP:  return pads[selectedPad].loopMode;
            case BTN_NORM_REV:      return pads[selectedPad].reverseMode;
            case BTN_START_PT:      return trimMode == TRIM_START;
            case BTN_END_PT:        return trimMode == TRIM_END;
            case BTN_TIME:          return timeMode;
            case BTN_TAP:           return (std::fmod(masterBeatPhase, 1.0) < 0.18) && (loopTrackPlay || activeVoiceCount() > 0);
            case BTN_AUDIO_IN:      return audioInEnabled;
            default: break;
        }
        if (ctrlId >= BTN_PAD_1 && ctrlId <= BTN_PAD_8) {
            int local = ctrlId - BTN_PAD_1;
            int padIdx = currentBank * PADS_PER_BANK + local;
            if (recState != REC_IDLE && padIdx == recTargetPad) return true;
            if (jobMode == JOB_MENU) return true;
            if (jobMode == JOB_SCALE) return true;
            for (const auto& v : voices) {
                if (v.active && v.padIdx == padIdx && !(v.isLoopTrack && v.loopMuted))
                    return true;
            }
            // Keep currently selected pad ALWAYS lit (empty or loaded!) just like real hardware
            if (padIdx == selectedPad) return true;
        }
        return false;
    }

    LcdSnapshot getLcdSnapshotUnlocked() const {
        LcdSnapshot s;
        const auto& slot = pads[selectedPad];
        s.stereo       = (recState != REC_IDLE) ? recStereo : slot.stereo;
        s.grade        = (recState != REC_IDLE) ? recGrade  : slot.grade;
        s.micInput     = micMode;
        s.gateMode     = slot.gateMode;
        s.loopMode     = slot.loopMode;
        s.reverseMode  = slot.reverseMode;
        s.recAuto      = recAutoStart;
        s.isRecording  = (recState == REC_ACTIVE || recState == REC_WAIT_TRG);
        s.isResampling = resampling && (recState != REC_IDLE);
        s.midiSyncExt  = midiSyncExt;
        s.midiPulse    = (midiPulseFrames > 0);
        s.loopTrackOn  = loopTrackPlay;
        s.beatNumber   = std::clamp((int)std::floor(masterBeatPhase) + 1, 1, 4);
        s.peakLevel    = meterPeak;
        s.memUsedFrac  = std::clamp((float)cachedFlashBytes / (float)FLASH_MEMORY_BYTES, 0.0f, 1.0f);

        if (statusHoldMs > 0 || recState != REC_IDLE || jobMode != JOB_NONE || confirmPending != CONFIRM_NONE || trimMode != TRIM_NONE) {
            std::snprintf(s.line1, sizeof(s.line1), "%.15s", statusLine1);
            std::snprintf(s.line2, sizeof(s.line2), "%.15s", statusLine2);
        } else if (loopTrackPlay) {
            std::snprintf(s.line1, sizeof(s.line1), "LoopTr  ");
            std::snprintf(s.line2, sizeof(s.line2), " %3d %s", (int)std::round(masterBpm), padCode(selectedPad).c_str());
        } else {
            if (slot.hasData) {
                std::string nm = slot.label.empty() ? "Sample" : slot.label;
                std::snprintf(s.line1, sizeof(s.line1), "%-8.8s", nm.c_str());
                std::snprintf(s.line2, sizeof(s.line2), " %3d %s", (int)std::round(slot.detectedBpm), padCode(selectedPad).c_str());
            } else {
                std::snprintf(s.line1, sizeof(s.line1), "Empty   ");
                std::snprintf(s.line2, sizeof(s.line2), " --- %s", padCode(selectedPad).c_str());
            }
        }
        return s;
    }
    enum ConfirmType { CONFIRM_NONE, CONFIRM_DELETE, CONFIRM_EXTRACT, CONFIRM_CLEAR_BANK };

    mutable std::mutex mtx;
    std::array<SampleSlot, TOTAL_PADS> pads;
    std::array<Voice, MAX_MONO_VOICES> voices;
    EffectProcessor fx;

    int currentBank      = 0;   // 0=A, 1=B, 2=C
    int pendingBank      = -1;
    int selectedPad      = 0;   // 0..23
    uint64_t nextTrigId  = 1;

    // Knobs (0..1)
    float knobVolume = 0.80f;
    float knobFx1    = 0.38f;
    float knobFx2    = 0.62f;
    float smoothVol  = 0.80f;
    float smoothFx1  = 0.38f;
    float smoothFx2  = 0.62f;

    // Modes & Effects
    EffectType activeEffect = FX_NONE;
    bool loopTrackPlay      = false;
    bool scratchMode        = false;
    bool timeMode           = false;
    bool holdPressed        = false;
    bool audioInEnabled     = false;
    bool audioInFxTarget    = false;
    bool micMode            = false;
    float realtimeTimeRatio = 1.0f;

    // Ribbon Controller
    bool  ribbonTouching  = false;
    float ribbonPos       = 0.5f;
    float prevRibbonPos   = 0.5f;
    float scratchVel      = 0.0f;
    bool  ribbonModActive = false;
    float ribbonFxVal     = 0.5f;

    // Clock & Tempo
    float  masterBpm       = 120.0f;
    double masterBeatPhase = 0.0;
    float  lastHostSr      = (float)HOST_SAMPLE_RATE;
    std::chrono::steady_clock::time_point lastTapTime;
    bool hasLastTap = false;

    // MIDI Settings
    int  midiChannel     = 0;     // 0 = OMNI, 1..16
    bool midiSyncExt     = false; // false = Int, true = Ext
    int  midiPulseFrames = 0;
    std::chrono::steady_clock::time_point lastMidiClock;
    bool hasLastMidiClock = false;

    // Recording & Resampling
    RecState    recState     = REC_IDLE;
    bool        resampling   = false;
    bool        recStereo    = false;
    bool        recAutoStart = true;
    SampleGrade recGrade     = GRADE_STD;
    int         recTargetPad = 0;
    std::vector<float> recBuffer;

    // Editing & JOB State Machine
    JobMode     jobMode        = JOB_NONE;
    int         jobStep        = 0;
    int         jobSourcePad   = 0;
    int         scaleSourcePad = 0;
    TrimMode    trimMode       = TRIM_NONE;
    ConfirmType confirmPending = CONFIRM_NONE;

    // Metering & LCD Status
    float meterPeak        = 0.0f;
    int   cachedFlashBytes = 0;
    char  statusLine1[16]  = "RK-200  ";
    char  statusLine2[16]  = "READY   ";
    int   statusHoldMs     = 1400;

    void setStatus(const char* l1, const char* l2, int holdMs = 1200) {
        std::snprintf(statusLine1, sizeof(statusLine1), "%-8.8s", l1);
        std::snprintf(statusLine2, sizeof(statusLine2), "%-8.8s", l2);
        statusHoldMs = holdMs;
    }

    int totalFlashBytesUsed() const {
        int sum = 0;
        for (const auto& p : pads) sum += p.flashBytes;
        return sum;
    }

    void recalcFlashUsage() {
        cachedFlashBytes = totalFlashBytesUsed();
    }

    int maxAllowedVoiceUnits() const {
        return scratchMode ? SCRATCH_VOICES : MAX_MONO_VOICES;
    }

    int activeVoiceCount() const {
        int units = 0;
        for (const auto& v : voices) {
            if (v.active) units += (pads[v.padIdx].stereo ? 2 : 1);
        }
        return units;
    }

    int activeScratchVoice() const {
        for (int i = 0; i < MAX_MONO_VOICES; ++i) {
            if (voices[i].active && voices[i].isScratch) return i;
        }
        return -1;
    }

    void enforceVoiceLimit() {
        int limit = maxAllowedVoiceUnits();
        while (activeVoiceCount() > limit) {
            int oldest = -1;
            uint64_t bestId = UINT64_MAX;
            for (int i = 0; i < MAX_MONO_VOICES; ++i) {
                if (voices[i].active && !voices[i].isScratch && voices[i].triggerId < bestId) {
                    bestId = voices[i].triggerId;
                    oldest = i;
                }
            }
            if (oldest < 0) break;
            voices[oldest].active = false;
        }
    }

    void stopAllVoices() {
        for (auto& v : voices) v.active = false;
    }

    void toggleEffect(EffectType e) {
        if (activeEffect == e) {
            activeEffect = FX_NONE;
            setStatus("FX Off  ", padCode(selectedPad).c_str(), 800);
        } else {
            activeEffect = e;
            fx.reset();
            setStatus(effectName(e), audioInFxTarget ? "AUDIO IN" : padCode(selectedPad).c_str(), 1200);
        }
    }

    void selectBank(int b) {
        b = std::clamp(b, 0, NUM_BANKS - 1);
        if (loopTrackPlay && b != currentBank) {
            // Queue seamless bank switch at end of current bar!
            pendingBank = b;
            char b2[16];
            std::snprintf(b2, sizeof(b2), "Next %c  ", (char)('A' + b));
            setStatus("LoopTr  ", b2, 1200);
            return;
        }
        currentBank = b;
        selectedPad = currentBank * PADS_PER_BANK + (selectedPad % PADS_PER_BANK);
        char b2[16];
        std::snprintf(b2, sizeof(b2), "Bank %c  ", (char)('A' + b));
        setStatus("Select  ", b2, 700);
    }

    void exitModes() {
        if (recState != REC_IDLE) cancelRecording();
        jobMode = JOB_NONE;
        trimMode = TRIM_NONE;
        confirmPending = CONFIRM_NONE;
        setStatus(loopTrackPlay ? "LoopTr  " : "PadPlay ", padCode(selectedPad).c_str(), 700);
    }

    int findFirstEmptyPadInBank(int bank) const {
        for (int p = 0; p < PADS_PER_BANK; ++p) {
            int idx = bank * PADS_PER_BANK + p;
            if (!pads[idx].hasData) return idx;
        }
        return selectedPad;
    }

    void startLoopTrackForBank(int bank) {
        stopAllVoices();
        int usedUnits = 0;
        int limit = maxAllowedVoiceUnits();
        for (int p = 0; p < PADS_PER_BANK; ++p) {
            int idx = bank * PADS_PER_BANK + p;
            const auto& slot = pads[idx];
            if (!slot.hasData || !slot.loopMode) continue;
            int need = slot.stereo ? 2 : 1;
            if (usedUnits + need > limit) break;
            for (auto& v : voices) {
                if (!v.active) {
                    v.active = true;
                    v.padIdx = idx;
                    v.playPos = slot.reverseMode ? (double)(slot.endFrame - 1) : (double)slot.startFrame;
                    v.grainAStart = v.playPos;
                    v.grainBStart = v.playPos;
                    v.grainPhase = 0.0;
                    v.velocity = 1.0f;
                    v.pitchRatio = 1.0f;
                    v.isLoopTrack = true;
                    v.loopMuted = false;
                    v.isScratch = false;
                    v.fadingOut = false;
                    v.fadeGain = 1.0f;
                    v.triggerId = nextTrigId++;
                    usedUnits += need;
                    break;
                }
            }
        }
    }

    void toggleLoopMute(int padIdx) {
        for (auto& v : voices) {
            if (v.active && v.isLoopTrack && v.padIdx == padIdx) {
                v.loopMuted = !v.loopMuted;
                selectedPad = padIdx;
                audioInFxTarget = false;
                setStatus(v.loopMuted ? "Mute    " : "Play    ", padCode(padIdx).c_str(), 600);
                return;
            }
        }
        // If pad is a ONE SHOT inside Loop-Track Play, trigger it on top!
        if (pads[padIdx].hasData && !pads[padIdx].loopMode) {
            selectedPad = padIdx;
            audioInFxTarget = false;
            triggerPadLocked(padIdx, 1.0f, 1.0f, false);
        }
    }

    void triggerPadLocked(int padIdx, float velocity, float pitchRatio, bool asScratch) {
        const auto& slot = pads[padIdx];
        if (!slot.hasData || slot.activeFrames() <= 0) return;

        // If loop mode in normal Pad Play and already playing (not Gate & not Scale), pressing again stops it!
        if (slot.loopMode && !slot.gateMode && !asScratch && jobMode != JOB_SCALE) {
            for (auto& v : voices) {
                if (v.active && !v.isLoopTrack && v.padIdx == padIdx) {
                    v.fadingOut = true;
                    return;
                }
            }
        }

        // Retrigger existing voice for same pad if already sounding (except Scale mode)
        int slotIdx = -1;
        if (jobMode != JOB_SCALE) {
            for (int i = 0; i < MAX_MONO_VOICES; ++i) {
                if (voices[i].active && voices[i].padIdx == padIdx) {
                    slotIdx = i;
                    break;
                }
            }
        }

        // Otherwise find free voice or steal oldest
        if (slotIdx < 0) {
            int need = slot.stereo ? 2 : 1;
            int limit = maxAllowedVoiceUnits();
            while (activeVoiceCount() + need > limit) {
                int oldest = -1;
                uint64_t bestId = UINT64_MAX;
                for (int i = 0; i < MAX_MONO_VOICES; ++i) {
                    if (voices[i].active && voices[i].triggerId < bestId) {
                        bestId = voices[i].triggerId;
                        oldest = i;
                    }
                }
                if (oldest < 0) break;
                voices[oldest].active = false;
            }
            for (int i = 0; i < MAX_MONO_VOICES; ++i) {
                if (!voices[i].active) { slotIdx = i; break; }
            }
        }
        if (slotIdx < 0) slotIdx = 0;

        auto& v = voices[slotIdx];
        v.active      = true;
        v.padIdx      = padIdx;
        v.playPos     = slot.reverseMode ? (double)(slot.endFrame - 1) : (double)slot.startFrame;
        v.grainAStart = v.playPos;
        v.grainBStart = v.playPos;
        v.grainPhase  = 0.0;
        v.velocity    = velocity;
        v.pitchRatio  = pitchRatio;
        v.isLoopTrack = false;
        v.loopMuted   = false;
        v.isScratch   = asScratch || scratchMode;
        v.gateHeld    = true;
        v.fadingOut   = false;
        v.fadeGain    = 1.0f;
        v.triggerId   = nextTrigId++;
    }

    void releaseVoiceForPad(int padIdx, bool forceGate) {
        for (auto& v : voices) {
            if (v.active && v.padIdx == padIdx && v.gateHeld) {
                v.gateHeld = false;
                if (forceGate || pads[padIdx].gateMode) {
                    v.fadingOut = true;
                }
            }
        }
    }

    void handlePadDown(int localPad) {
        int padIdx = currentBank * PADS_PER_BANK + localPad;

        // Recording pad selection
        if (recState == REC_STANDBY) {
            recTargetPad = padIdx;
            selectedPad = padIdx;
            setStatus(resampling ? "Resmpl? " : "RecPad? ", padCode(padIdx).c_str(), 0);
            return;
        }

        // JOB Mode dispatch (Pads 1..8 match bottom legend!)
        if (jobMode == JOB_MENU) {
            switch (localPad) {
                case 0: // SCALE
                    if (pads[selectedPad].hasData) {
                        jobMode = JOB_SCALE;
                        scaleSourcePad = selectedPad;
                        setStatus("Scale   ", padCode(scaleSourcePad).c_str(), 0);
                    } else {
                        setStatus("Empty!  ", padCode(selectedPad).c_str(), 1000);
                    }
                    break;
                case 1: // TIME STRETCH
                    jobMode = JOB_TIME_STRETCH;
                    jobStep = 0;
                    setStatus("T-Strch ", "Slave?  ", 0);
                    break;
                case 2: // COPY
                    jobMode = JOB_COPY;
                    jobStep = 0;
                    setStatus("Copy    ", "SrcPad? ", 0);
                    break;
                case 3: // PAD VOL
                    jobMode = JOB_PAD_VOL;
                    {
                        char b2[16];
                        std::snprintf(b2, sizeof(b2), "Vol %3d ", pads[selectedPad].padVolume);
                        setStatus("PadVol  ", b2, 0);
                    }
                    break;
                case 4: // SAVE (CARD)
                    jobMode = JOB_NONE;
                    setStatus("CardSave", padCode(selectedPad).c_str(), 1200);
                    if (onRequestSaveDialog) onRequestSaveDialog(selectedPad);
                    break;
                case 5: // LOAD (CARD)
                    jobMode = JOB_NONE;
                    setStatus("CardLoad", padCode(selectedPad).c_str(), 1200);
                    if (onRequestLoadDialog) onRequestLoadDialog(selectedPad);
                    break;
                case 6: // DELETE (CARD / BANK)
                    jobMode = JOB_NONE;
                    confirmPending = CONFIRM_CLEAR_BANK;
                    setStatus("ClrBank?", "YES / NO", 0);
                    break;
                case 7: // MIDI
                    jobMode = JOB_MIDI;
                    showMidiLcd();
                    break;
            }
            return;
        }

        if (jobMode == JOB_SCALE) {
            // Major scale intervals across Pads 1..8: C, D, E, F, G, A, B, C
            static constexpr float SEMI[8] = { 0, 2, 4, 5, 7, 9, 11, 12 };
            float ratio = std::pow(2.0f, SEMI[localPad] / 12.0f);
            triggerPadLocked(scaleSourcePad, 1.0f, ratio, false);
            return;
        }

        if (jobMode == JOB_TIME_STRETCH) {
            if (jobStep == 0) {
                if (!pads[padIdx].hasData) { setStatus("Empty!  ", padCode(padIdx).c_str(), 1000); return; }
                jobSourcePad = padIdx;
                jobStep = 1;
                setStatus("Master? ", padCode(padIdx).c_str(), 0);
            } else {
                if (padIdx == jobSourcePad || !pads[padIdx].hasData) {
                    setStatus("Err Pad ", padCode(padIdx).c_str(), 1200);
                    return;
                }
                offlineTimeStretchSlot(pads[jobSourcePad], pads[padIdx].detectedBpm);
                recalcFlashUsage();
                jobMode = JOB_NONE;
                setStatus("Stretched", padCode(jobSourcePad).c_str(), 1400);
            }
            return;
        }

        if (jobMode == JOB_COPY) {
            if (jobStep == 0) {
                if (!pads[padIdx].hasData) { setStatus("Empty!  ", padCode(padIdx).c_str(), 1000); return; }
                jobSourcePad = padIdx;
                jobStep = 1;
                setStatus("DestPad?", padCode(padIdx).c_str(), 0);
            } else {
                if (padIdx == jobSourcePad) { jobMode = JOB_NONE; return; }
                int need = pads[jobSourcePad].flashBytes;
                int usedOther = totalFlashBytesUsed() - pads[padIdx].flashBytes;
                if (usedOther + need > FLASH_MEMORY_BYTES) {
                    setStatus("MemFull!", "896 KB  ", 1500);
                } else {
                    pads[padIdx] = pads[jobSourcePad];
                    selectedPad = padIdx;
                    recalcFlashUsage();
                    setStatus("Copied! ", padCode(padIdx).c_str(), 1200);
                }
                jobMode = JOB_NONE;
            }
            return;
        }

        // HOLD + Pad selects pad (for editing / FX assignment) without retriggering!
        if (holdPressed) {
            selectedPad = padIdx;
            audioInFxTarget = false;
            setStatus("Select  ", padCode(padIdx).c_str(), 800);
            return;
        }

        // Loop-Track Play mode: toggle mute/unmute
        if (loopTrackPlay) {
            toggleLoopMute(padIdx);
            return;
        }

        // Normal Pad Play!
        selectedPad = padIdx;
        audioInFxTarget = false;
        triggerPadLocked(padIdx, 1.0f, 1.0f, false);
    }

    void handleIncDec(int delta) {
        // Confirm prompts (Delete / Extract / Clear Bank)
        if (confirmPending != CONFIRM_NONE) {
            if (delta > 0) {
                if (confirmPending == CONFIRM_DELETE) {
                    stopVoicesForPad(selectedPad);
                    pads[selectedPad].clear();
                    recalcFlashUsage();
                    setStatus("Deleted ", padCode(selectedPad).c_str(), 1100);
                } else if (confirmPending == CONFIRM_EXTRACT) {
                    extractSelectedPad();
                } else if (confirmPending == CONFIRM_CLEAR_BANK) {
                    stopAllVoices();
                    for (int p = 0; p < PADS_PER_BANK; ++p)
                        pads[currentBank * PADS_PER_BANK + p].clear();
                    recalcFlashUsage();
                    setStatus("Cleared ", "Bank    ", 1200);
                }
            } else {
                setStatus("Cancel  ", padCode(selectedPad).c_str(), 800);
            }
            confirmPending = CONFIRM_NONE;
            return;
        }

        if (recState == REC_STANDBY) {
            recAutoStart = !recAutoStart;
            setStatus(recAutoStart ? "Rec AUTO" : "Rec MANU", padCode(recTargetPad).c_str(), 0);
            return;
        }

        if (jobMode == JOB_PAD_VOL) {
            pads[selectedPad].padVolume = std::clamp(pads[selectedPad].padVolume + delta * 4, 0, 127);
            char b2[16];
            std::snprintf(b2, sizeof(b2), "Vol %3d ", pads[selectedPad].padVolume);
            setStatus("PadVol  ", b2, 0);
            return;
        }

        if (jobMode == JOB_MIDI) {
            if (delta > 0) {
                midiChannel = (midiChannel + 1) % 17; // 0=OMNI, 1..16
            } else {
                midiSyncExt = !midiSyncExt;
            }
            showMidiLcd();
            return;
        }

        if (trimMode != TRIM_NONE && pads[selectedPad].hasData) {
            auto& s = pads[selectedPad];
            int step = std::max(16, s.numFrames / 200);
            if (trimMode == TRIM_START) {
                s.startFrame = std::clamp(s.startFrame + delta * step, 0, std::max(0, s.endFrame - 64));
            } else {
                s.endFrame = std::clamp(s.endFrame + delta * step, std::min(s.numFrames, s.startFrame + 64), s.numFrames);
            }
            s.recalculateBpm();
            showTrimLcd();
            return;
        }

        // Default: adjust master BPM (60..240)
        masterBpm = std::clamp(masterBpm + (float)delta, 60.0f, 240.0f);
        char b2[16];
        std::snprintf(b2, sizeof(b2), " %3d BPM", (int)std::round(masterBpm));
        setStatus("Tempo   ", b2, 900);
    }

    void showMidiLcd() {
        char l1[16], l2[16];
        if (midiChannel == 0) std::snprintf(l1, sizeof(l1), "MIDI All");
        else                  std::snprintf(l1, sizeof(l1), "MIDI C%02d", midiChannel);
        std::snprintf(l2, sizeof(l2), "Sync %s", midiSyncExt ? "Ext" : "Int");
        setStatus(l1, l2, 0);
    }

    void handleTrimButton(TrimMode mode) {
        auto& s = pads[selectedPad];
        if (!s.hasData) return;
        // If sample is actively playing, capture current playhead on the fly!
        for (const auto& v : voices) {
            if (v.active && v.padIdx == selectedPad) {
                int pos = std::clamp((int)v.playPos, 0, s.numFrames - 1);
                if (mode == TRIM_START && pos < s.endFrame - 64) s.startFrame = pos;
                if (mode == TRIM_END && pos > s.startFrame + 64) s.endFrame = pos;
                s.recalculateBpm();
                break;
            }
        }
        trimMode = (trimMode == mode) ? TRIM_NONE : mode;
        if (trimMode != TRIM_NONE) showTrimLcd();
        else setStatus("TrimDone", padCode(selectedPad).c_str(), 800);
    }

    void adjustTrimByKnob(float norm01) {
        auto& s = pads[selectedPad];
        if (trimMode == TRIM_START) {
            s.startFrame = std::clamp((int)(norm01 * (s.endFrame - 64)), 0, std::max(0, s.endFrame - 64));
        } else if (trimMode == TRIM_END) {
            int minE = std::min(s.numFrames, s.startFrame + 64);
            s.endFrame = std::clamp(minE + (int)(norm01 * (s.numFrames - minE)), minE, s.numFrames);
        }
        s.recalculateBpm();
        showTrimLcd();
    }

    void showTrimLcd() {
        const auto& s = pads[selectedPad];
        char l1[16], l2[16];
        int pct = (s.numFrames > 0)
            ? (int)(100.0f * (trimMode == TRIM_START ? s.startFrame : s.endFrame) / s.numFrames)
            : 0;
        std::snprintf(l1, sizeof(l1), "%s %3d%%", (trimMode == TRIM_START) ? "StPt" : "EdPt", pct);
        std::snprintf(l2, sizeof(l2), "%3dB %s", (int)std::round(s.detectedBpm), padCode(selectedPad).c_str());
        setStatus(l1, l2, 0);
    }

    void extractSelectedPad() {
        auto& s = pads[selectedPad];
        if (!s.hasData) return;
        stopVoicesForPad(selectedPad);
        int ch = s.stereo ? 2 : 1;
        int s0 = std::clamp(s.startFrame, 0, s.numFrames - 1);
        int s1 = std::clamp(s.endFrame, s0 + 1, s.numFrames);
        int nf = s1 - s0;
        std::vector<float> trimmed((size_t)nf * ch);
        std::memcpy(trimmed.data(), s.pcm.data() + (size_t)s0 * ch, (size_t)nf * ch * sizeof(float));
        s.pcm = std::move(trimmed);
        s.numFrames = nf;
        s.startFrame = 0;
        s.endFrame = nf;
        s.recalculateBpm();
        s.updateFlashBytes();
        recalcFlashUsage();
        trimMode = TRIM_NONE;
        setStatus("Extract!", padCode(selectedPad).c_str(), 1200);
    }

    void handleStartStop() {
        if (recState == REC_STANDBY) {
            recBuffer.clear();
            if (recAutoStart) {
                recState = REC_WAIT_TRG;
                setStatus("WaitTrg ", padCode(recTargetPad).c_str(), 0);
            } else {
                recState = REC_ACTIVE;
                setStatus(resampling ? "Resmp..." : "Rec...  ", padCode(recTargetPad).c_str(), 0);
            }
            return;
        }
        if (recState == REC_WAIT_TRG || recState == REC_ACTIVE) {
            finishRecordingLocked(lastHostSr);
            return;
        }
        // Outside recording: stops all playing voices / toggles Loop-Track Play!
        if (activeVoiceCount() > 0) {
            loopTrackPlay = false;
            stopAllVoices();
            setStatus("Stopped ", padCode(selectedPad).c_str(), 700);
        } else if (pads[selectedPad].hasData) {
            triggerPadLocked(selectedPad, 1.0f, 1.0f, false);
        }
    }

    int computeMaxRecFrames(int targetPad, bool stereo, SampleGrade grade, float hostSr) const {
        int usedOther = totalFlashBytesUsed() - pads[targetPad].flashBytes;
        int availBytes = std::max(0, FLASH_MEMORY_BYTES - usedOther);
        int ch = stereo ? 2 : 1;
        double maxNativeFrames = (double)(availBytes * 2) / (double)ch;
        double maxSec = maxNativeFrames / (double)gradeSampleRate(grade);
        return std::max(0, (int)(maxSec * hostSr));
    }

    void finishRecordingLocked(float hostSr) {
        int capturedFrames = (int)(recBuffer.size() / 2);
        if (capturedFrames > 256) {
            stopVoicesForPad(recTargetPad);
            resampleToGrade(recBuffer.data(), capturedFrames, 2, hostSr, recGrade, recStereo, true, pads[recTargetPad]);
            pads[recTargetPad].label = resampling ? "RESMPL" : "SAMPLE";
            pads[recTargetPad].loopMode = false;
            pads[recTargetPad].gateMode = false;
            pads[recTargetPad].padVolume = 100;
            selectedPad = recTargetPad;
            recalcFlashUsage();
            setStatus("RecDone!", padCode(recTargetPad).c_str(), 1500);
        } else {
            setStatus("RecCncl ", padCode(recTargetPad).c_str(), 1000);
        }
        recState = REC_IDLE;
        resampling = false;
        recBuffer.clear();
    }

    void cancelRecording() {
        recState = REC_IDLE;
        resampling = false;
        recBuffer.clear();
        setStatus("Rec Off ", padCode(selectedPad).c_str(), 700);
    }

    void handleTapTempo() {
        auto now = std::chrono::steady_clock::now();
        if (hasLastTap) {
            double dt = std::chrono::duration<double>(now - lastTapTime).count();
            if (dt > 0.24 && dt < 1.15) {
                float bpm = (float)(60.0 / dt);
                masterBpm = std::clamp(masterBpm * 0.5f + bpm * 0.5f, 60.0f, 240.0f);
                char b2[16];
                std::snprintf(b2, sizeof(b2), " %3d BPM", (int)std::round(masterBpm));
                setStatus("TapBPM  ", b2, 900);
            }
        }
        lastTapTime = now;
        hasLastTap = true;
    }

    void stopVoicesForPad(int padIdx) {
        for (auto& v : voices) {
            if (v.active && v.padIdx == padIdx) v.active = false;
        }
    }

    static inline void readPcmInterp(const SampleSlot& slot, double framePos, float& outL, float& outR) {
        int s0 = std::clamp(slot.startFrame, 0, slot.numFrames - 1);
        int s1 = std::clamp(slot.endFrame, s0 + 1, slot.numFrames);
        int len = s1 - s0;
        double rel = framePos - s0;
        while (rel < 0.0) rel += len;
        while (rel >= len) rel -= len;
        int i0 = s0 + (int)rel;
        int i1 = s0 + (((int)rel + 1) % len);
        float frac = (float)(rel - std::floor(rel));
        if (slot.stereo) {
            outL = slot.pcm[(size_t)i0 * 2]     + (slot.pcm[(size_t)i1 * 2]     - slot.pcm[(size_t)i0 * 2])     * frac;
            outR = slot.pcm[(size_t)i0 * 2 + 1] + (slot.pcm[(size_t)i1 * 2 + 1] - slot.pcm[(size_t)i0 * 2 + 1]) * frac;
        } else {
            float m = slot.pcm[(size_t)i0] + (slot.pcm[(size_t)i1] - slot.pcm[(size_t)i0]) * frac;
            outL = outR = m;
        }
    }

    void sampleVoice(Voice& v, const SampleSlot& slot, float hostSr, float effBpm, float& outL, float& outR) {
        int s0 = std::clamp(slot.startFrame, 0, slot.numFrames - 1);
        int s1 = std::clamp(slot.endFrame, s0 + 1, slot.numFrames);
        int len = s1 - s0;
        if (len <= 1) { v.active = false; return; }

        double baseStep = (double)slot.sampleRate / (double)hostSr;
        double dir = slot.reverseMode ? -1.0 : 1.0;

        // 1. Vinyl SCRATCH mode via Ribbon Controller!
        if (v.isScratch && scratchMode && (ribbonTouching || std::abs(scratchVel) > 0.01f)) {
            double step = baseStep * (double)scratchVel;
            readPcmInterp(slot, v.playPos, outL, outR);
            v.playPos += step;
            while (v.playPos < s0) v.playPos += len;
            while (v.playPos >= s1) v.playPos -= len;
            return;
        }

        // 2. Authentic Zero-Lag Sample-Direct LOOP REMIX (rearranges & reverses sample chunks!)
        bool doLoopRemix = (activeEffect == FX_LOOP_REMIX) && !audioInFxTarget && (v.padIdx == selectedPad);

        // 3. Pitch-Preserving Time-Stretch (Loop-Track Play OR TIME effect!)
        float tempoRatio = 1.0f;
        if (v.isLoopTrack) {
            float origBpm = std::clamp(slot.detectedBpm, 40.0f, 300.0f);
            tempoRatio = std::clamp(effBpm / origBpm, 0.4f, 2.5f);
        }
        if (timeMode && v.padIdx == selectedPad) {
            tempoRatio *= realtimeTimeRatio;
        }

        if (doLoopRemix) {
            double normPh = (v.playPos - s0) / (double)len;
            double remappedPh = normPh;
            float env = 1.0f;
            LoopRemixMapper::mapPhase(normPh, smoothFx1, smoothFx2, remappedPh, env);
            double readFrame = s0 + remappedPh * (double)len;
            readPcmInterp(slot, readFrame, outL, outR);
            outL *= env;
            outR *= env;
            v.playPos += dir * baseStep * (double)tempoRatio * (double)v.pitchRatio;
            if (slot.loopMode || v.isLoopTrack) {
                while (v.playPos >= s1) v.playPos -= len;
                while (v.playPos < s0)  v.playPos += len;
            } else if (v.playPos >= s1 || v.playPos < s0) {
                v.active = false;
            }
            return;
        }

        if (std::abs(tempoRatio - 1.0f) > 0.008f) {
            // Dual overlapping Hann-windowed granular time-stretcher (preserves pitch!)
            double grainFrames = std::clamp((double)slot.sampleRate * 0.038, 128.0, (double)len * 0.5);
            double grainInc = (baseStep * v.pitchRatio) / grainFrames;

            double phA = v.grainPhase;
            double phB = std::fmod(v.grainPhase + 0.5, 1.0);
            float wA = 0.5f * (1.0f - std::cos(TWO_PI_F * (float)phA));
            float wB = 0.5f * (1.0f - std::cos(TWO_PI_F * (float)phB));

            float aL, aR, bL, bR;
            readPcmInterp(slot, v.grainAStart + dir * phA * grainFrames, aL, aR);
            readPcmInterp(slot, v.grainBStart + dir * phB * grainFrames, bL, bR);
            outL = aL * wA + bL * wB;
            outR = aR * wA + bR * wB;

            double prevPh = v.grainPhase;
            v.grainPhase += grainInc;
            v.playPos += dir * baseStep * (double)tempoRatio;

            if (slot.loopMode || v.isLoopTrack) {
                while (v.playPos >= s1) v.playPos -= len;
                while (v.playPos < s0)  v.playPos += len;
            } else if (v.playPos >= s1 || v.playPos < s0) {
                v.active = false;
                return;
            }

            if (v.grainPhase >= 1.0) {
                v.grainPhase -= 1.0;
                v.grainAStart = v.playPos;
            }
            if (prevPh < 0.5 && v.grainPhase >= 0.5) {
                v.grainBStart = v.playPos;
            }
            return;
        }

        // 4. Direct linear-interpolated playback (normal / reverse / Scale pitch)
        readPcmInterp(slot, v.playPos, outL, outR);
        v.playPos += dir * baseStep * (double)v.pitchRatio;

        if (slot.loopMode || v.isLoopTrack) {
            while (v.playPos >= s1) v.playPos -= len;
            while (v.playPos < s0)  v.playPos += len;
        } else {
            if (v.playPos >= s1 || v.playPos < s0) {
                v.active = false;
            }
        }
    }
};

} // namespace su200
