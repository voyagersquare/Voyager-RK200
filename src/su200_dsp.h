#pragma once
#include "su200_types.h"
#include "su200_adpcm.h"
#include <cmath>
#include <vector>
#include <array>
#include <algorithm>

namespace su200 {

constexpr float PI_F     = 3.14159265358979323846f;
constexpr float TWO_PI_F = 6.28318530717959647692f;

// ---------------------------------------------------------------------------
// 4-Pole 24dB/oct ZDF Resonant Ladder Filter (SU200 FILTER effect)
// ---------------------------------------------------------------------------
class ResonantFilter {
public:
    void reset() {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 4; ++i)
                s[c][i] = 0.0f;
    }

    void process(float& l, float& r, float cutoffNorm, float resoNorm, float sr) {
        // Exponential sweep 50 Hz .. 18500 Hz
        float fc = 50.0f * std::pow(370.0f, std::clamp(cutoffNorm, 0.0f, 1.0f));
        fc = std::clamp(fc, 40.0f, sr * 0.44f);
        float g = std::tan(PI_F * fc / sr);
        float G = g / (1.0f + g);
        float k = std::clamp(resoNorm, 0.0f, 1.0f) * 3.85f; // up to juicy near-self-oscillation

        float in[2] = { l, r };
        for (int c = 0; c < 2; ++c) {
            float G2 = G * G;
            float G3 = G2 * G;
            float G4 = G3 * G;
            float S = G3 * s[c][0] + G2 * s[c][1] + G * s[c][2] + s[c][3];
            float u = (in[c] - k * S) / (1.0f + k * G4);
            // Soft diode saturation inside the ladder
            u = std::tanh(u * 1.15f);

            float y = u;
            for (int st = 0; st < 4; ++st) {
                float v = (y - s[c][st]) * G;
                y = v + s[c][st];
                s[c][st] = y + v;
            }
            // Makeup gain when resonance eats bass
            in[c] = y * (1.0f + k * 0.18f);
        }
        l = in[0];
        r = in[1];
    }

private:
    float s[2][4] = {};
};

// ---------------------------------------------------------------------------
// Authentic Yamaha SU200 Sample-Direct Loop Remix Slice Remapper
// Divides a loop into 8 or 16 rhythmic chunks, rearranges order (Knob 1 TYPE),
// and applies reverse-slice & breakbeat variations (Knob 2 VARI) with zero lag!
// ---------------------------------------------------------------------------
struct LoopRemixMapper {
    // Given normalized loop phase (0..1), returns remapped loop phase (0..1)
    // and an edge crossfade envelope (0..1) to prevent slice-boundary clicks.
    static void mapPhase(double normPhase, float typeKnob, float variKnob, double& outPhase, float& outEnv) {
        static constexpr int PATTERNS[8][16] = {
            // 0: Normal -> subtle stutter on 4 & 8
            { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 },
            // 1: Breakbeat Funk Swap (snare/kick shuffle)
            { 0, 1, 6, 7, 4, 5, 2, 3, 8, 9, 14, 15, 12, 13, 10, 11 },
            // 2: Stutter Roll (beat 1 & 3 machine-gun)
            { 0, 0, 2, 3, 4, 5, 4, 7, 8, 8, 10, 11, 12, 12, 14, 14 },
            // 3: Half-Bar Flip (2nd half leads 1st half)
            { 8, 9, 10, 11, 12, 13, 14, 15, 0, 1, 2, 3, 4, 5, 6, 7 },
            // 4: Jungle Chop (rapid 16th syncopation)
            { 0, 4, 2, 6, 4, 0, 6, 2, 8, 12, 10, 14, 12, 8, 14, 15 },
            // 5: Double-Drop Repeat
            { 0, 1, 2, 3, 0, 1, 2, 3, 8, 9, 10, 11, 12, 13, 12, 13 },
            // 6: Reverse Order Loop (descending beat chunks)
            { 14, 15, 12, 13, 10, 11, 8, 9, 6, 7, 4, 5, 2, 3, 0, 1 },
            // 7: Glitch / IDM Scramble
            { 0, 0, 0, 5, 4, 11, 6, 6, 8, 3, 10, 10, 12, 15, 14, 7 }
        };

        normPhase = normPhase - std::floor(normPhase);
        int typeIdx = std::clamp((int)(typeKnob * 7.99f), 0, 7);
        int slices = (variKnob > 0.55f) ? 16 : 8;

        double scaled = normPhase * slices;
        int curSlice = std::clamp((int)scaled, 0, slices - 1);
        double posInSlice = scaled - curSlice;

        int srcSlice = (slices == 16)
            ? PATTERNS[typeIdx][curSlice]
            : (PATTERNS[typeIdx][curSlice * 2] / 2);

        // VARI knob introduces additional deterministic permutations & reversed chunks
        int variStep = (int)(variKnob * 5.99f);
        if (variStep >= 2 && ((curSlice + variStep) % 4 == 3)) {
            srcSlice = (srcSlice + variStep * 2) % slices;
        }
        bool reverseChunk = false;
        if (variKnob > 0.28f) {
            int revPeriod = (variKnob > 0.78f) ? 2 : ((variKnob > 0.52f) ? 3 : 4);
            if (((curSlice + typeIdx) % revPeriod) == 1) {
                reverseChunk = true;
            }
        }

        double readPos = reverseChunk ? (1.0 - posInSlice) : posInSlice;
        outPhase = ((double)srcSlice + readPos) / (double)slices;

        // Smooth 5% boundary crossfade prevents clicks on hard chunk jumps
        outEnv = 1.0f;
        if (posInSlice < 0.05) outEnv = (float)(posInSlice / 0.05);
        else if (posInSlice > 0.95) outEnv = (float)((1.0 - posInSlice) / 0.05);
    }
};

// ---------------------------------------------------------------------------
// Authentic Yamaha SU200 Multi-Effect DSP Processor (6 effects, 1 active at a time)
// Fully sample-rate scaled for WASAPI (44.1kHz) and ASIO (44.1..192kHz)!
// ---------------------------------------------------------------------------
class EffectProcessor {
public:
    static constexpr int MAX_DELAY_SAMPLES  = 192000 * 2; // 2 sec @ up to 192 kHz ASIO
    static constexpr int MAX_COMB_SAMPLES   = 8192;       // up to 42 ms @ 192 kHz

    EffectProcessor() {
        delayBufL.assign(MAX_DELAY_SAMPLES, 0.0f);
        delayBufR.assign(MAX_DELAY_SAMPLES, 0.0f);
        combBufL.assign(MAX_COMB_SAMPLES, 0.0f);
        combBufR.assign(MAX_COMB_SAMPLES, 0.0f);
    }

    void reset() {
        filter.reset();
        techFilter.reset();
        std::fill(delayBufL.begin(), delayBufL.end(), 0.0f);
        std::fill(delayBufR.begin(), delayBufR.end(), 0.0f);
        std::fill(combBufL.begin(), combBufL.end(), 0.0f);
        std::fill(combBufR.begin(), combBufR.end(), 0.0f);
        delayWrite = 0;
        combWrite = 0;
        lfoPhase = 0.0f;
        shCounter = 0.0f;
        shHoldL = shHoldR = 0.0f;
        dlyLpL = dlyLpR = 0.0f;
        distLpL = distLpR = 0.0f;
        distPreL = distPreR = 0.0f;
        sliceEnv = 1.0f;
        smoothedDelaySamp = 11025.0f;
    }

    // Process one stereo sample through the selected Yamaha SU200 effect.
    // knob1 = EFFECT CONTROL 1 (0..1), knob2 = EFFECT CONTROL 2 (0..1)
    // beatPhase = 0..4 (position within 1 bar in beats, driven by master BPM)
    void process(
        float& l, float& r,
        EffectType type,
        float knob1, float knob2,
        float bpm, double beatPhase, float sr
    ) {
        switch (type) {
            case FX_NONE:
            case FX_LOOP_REMIX:
                // Note: FX_LOOP_REMIX performs direct zero-lag slice remapping inside Su200Engine::sampleVoice!
                return;

            case FX_FILTER:
                // Knob 1 = RESONANCE, Knob 2 = CUTOFF
                filter.process(l, r, knob2, knob1, sr);
                return;

            case FX_DELAY:
                processDelay(l, r, knob1, knob2, bpm, sr);
                return;

            case FX_DIST_LOFI:
                processDistLofi(l, r, knob1, knob2, sr);
                return;

            case FX_TECH_MOD:
                processTechMod(l, r, knob1, knob2, sr);
                return;

            case FX_SLICE:
                processSlice(l, r, knob1, knob2, beatPhase, sr);
                return;
        }
    }

private:
    void processDelay(float& l, float& r, float level, float timeKnob, float bpm, float sr) {
        // Tempo-synced rhythmic divisions from 1/32 to 1/2 note with authentic tape pitch-glide
        static constexpr float DIVS[8] = { 0.125f, 0.25f, 0.375f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f };
        int divIdx = std::clamp((int)(timeKnob * 7.99f), 0, 7);
        float beatsPerSec = std::clamp(bpm, 60.0f, 240.0f) / 60.0f;
        float targetDelaySamp = std::clamp((DIVS[divIdx] / beatsPerSec) * sr, 64.0f, (float)(MAX_DELAY_SAMPLES - 8));
        // Sample-rate independent glide (~35ms time constant)
        float glideCoeff = 1.0f - std::exp(-1.0f / (0.035f * sr));
        smoothedDelaySamp += glideCoeff * (targetDelaySamp - smoothedDelaySamp);

        float readPos = (float)delayWrite - smoothedDelaySamp;
        if (readPos < 0.0f) readPos += MAX_DELAY_SAMPLES;
        int i0 = (int)readPos % MAX_DELAY_SAMPLES;
        int i1 = (i0 + 1) % MAX_DELAY_SAMPLES;
        float frac = readPos - std::floor(readPos);

        float wetL = delayBufL[i0] + (delayBufL[i1] - delayBufL[i0]) * frac;
        float wetR = delayBufR[i0] + (delayBufR[i1] - delayBufR[i0]) * frac;

        // Warm Yamaha dub feedback low-pass (~4.5 kHz damping)
        float dampCoeff = 1.0f - std::exp(-TWO_PI_F * 4500.0f / sr);
        dlyLpL += dampCoeff * (wetL - dlyLpL);
        dlyLpR += dampCoeff * (wetR - dlyLpR);

        float fb = 0.15f + 0.74f * std::clamp(level, 0.0f, 1.0f);
        delayBufL[delayWrite] = std::tanh(l + dlyLpR * fb);
        delayBufR[delayWrite] = std::tanh(r + dlyLpL * fb);
        delayWrite = (delayWrite + 1) % MAX_DELAY_SAMPLES;

        float wetMix = std::clamp(level, 0.0f, 1.0f) * 0.88f;
        l = l + wetL * wetMix;
        r = r + wetR * wetMix;
    }

    void processDistLofi(float& l, float& r, float lofi, float drive, float sr) {
        float srScale = sr / 44100.0f;

        // 1. LO-FI: Sample-rate decimation (44.1kHz -> ~1.6kHz) + bit-depth quantization (14->3.5 bit)
        if (lofi > 0.015f) {
            float decimateStep = (1.0f + std::pow(lofi, 2.0f) * 26.0f) * srScale;
            shCounter += 1.0f;
            if (shCounter >= decimateStep) {
                shCounter -= decimateStep;
                shHoldL = l;
                shHoldR = r;
            }
            float bits = 14.0f - lofi * 10.5f;
            float levels = std::pow(2.0f, bits);
            float ql = std::round(shHoldL * levels) / levels;
            float qr = std::round(shHoldR * levels) / levels;
            float mix = std::clamp(lofi * 1.35f, 0.0f, 1.0f);
            l = l * (1.0f - mix) + ql * mix;
            r = r * (1.0f - mix) + qr * mix;
        }

        // 2. DRIVE: Authentic Yamaha SU200 "Distortion with Lo-Pass Filter"
        if (drive > 0.015f) {
            // Subtle high-pass pre-emphasis keeps bass tight before asymmetric clipping
            float hpCoeff = 1.0f - std::exp(-TWO_PI_F * 95.0f / sr);
            distPreL += hpCoeff * (l - distPreL);
            distPreR += hpCoeff * (r - distPreR);
            float preL = l - distPreL * (0.45f * drive);
            float preR = r - distPreR * (0.45f * drive);

            float gain = 1.0f + std::pow(drive, 1.85f) * 28.0f;
            float dl = std::tanh(preL * gain + 0.12f * drive) - std::tanh(0.12f * drive);
            float dr = std::tanh(preR * gain + 0.12f * drive) - std::tanh(0.12f * drive);

            // Post-distortion warm low-pass filter (14 kHz -> 2.4 kHz as drive increases)
            float lpHz = 14000.0f * std::pow(0.17f, drive);
            float lpCoeff = 1.0f - std::exp(-TWO_PI_F * lpHz / sr);
            distLpL += lpCoeff * (dl - distLpL);
            distLpR += lpCoeff * (dr - distLpR);

            float makeup = 1.0f / (1.0f + drive * 0.30f);
            l = distLpL * makeup;
            r = distLpR * makeup;
        }
    }

    void processTechMod(float& l, float& r, float lfoDepth, float modSpeed, float sr) {
        // Authentic Yamaha SU200 TECH MOD:
        // Combines resonant LFO filter modulation ("LFO with resonance") + metallic comb flange!
        float srScale = sr / 44100.0f;
        float freq = 0.25f * std::pow(160.0f, std::clamp(modSpeed, 0.0f, 1.0f)); // 0.25 Hz .. 40 Hz
        lfoPhase += TWO_PI_F * freq / sr;
        if (lfoPhase >= TWO_PI_F) lfoPhase -= TWO_PI_F;

        float lfo = 0.5f + 0.5f * std::sin(lfoPhase);

        // Stage 1: Resonant LFO-swept lowpass filter (signature techno synth-like sweep!)
        float filtL = l, filtR = r;
        float modCut = std::clamp(0.18f + lfo * (0.15f + 0.68f * lfoDepth), 0.05f, 0.96f);
        float modRes = std::clamp(0.35f + 0.55f * lfoDepth, 0.0f, 0.92f);
        techFilter.process(filtL, filtR, modCut, modRes, sr);

        // Stage 2: Metallic high-feedback short comb flanger (0.4ms .. 6.5ms)
        float delaySamp = (16.0f + (1.0f - lfo) * (18.0f + 210.0f * std::clamp(lfoDepth, 0.0f, 1.0f))) * srScale;
        delaySamp = std::clamp(delaySamp, 2.0f, (float)(MAX_COMB_SAMPLES - 4));
        float rp = (float)combWrite - delaySamp;
        if (rp < 0.0f) rp += MAX_COMB_SAMPLES;
        int i0 = (int)rp % MAX_COMB_SAMPLES;
        int i1 = (i0 + 1) % MAX_COMB_SAMPLES;
        float frac = rp - std::floor(rp);

        float cL = combBufL[i0] + (combBufL[i1] - combBufL[i0]) * frac;
        float cR = combBufR[i0] + (combBufR[i1] - combBufR[i0]) * frac;

        float fb = 0.38f + 0.52f * std::clamp(lfoDepth, 0.0f, 1.0f);
        combBufL[combWrite] = std::tanh(filtL + cL * fb);
        combBufR[combWrite] = std::tanh(filtR - cR * fb); // stereo metallic spread
        combWrite = (combWrite + 1) % MAX_COMB_SAMPLES;

        // Metallic FM/ring-mod edge at upper LFO depths
        float ring = std::sin(lfoPhase * 6.0f);
        float ringMix = std::clamp((lfoDepth - 0.35f) * 0.45f, 0.0f, 0.30f);

        float wet = 0.35f + 0.60f * std::clamp(lfoDepth, 0.0f, 1.0f);
        float outL = filtL * (1.0f - wet * 0.45f) + cL * wet * 0.85f;
        float outR = filtR * (1.0f - wet * 0.45f) + cR * wet * 0.85f;
        l = outL * (1.0f - ringMix) + (outL * ring) * ringMix;
        r = outR * (1.0f - ringMix) + (outR * ring) * ringMix;
    }

    void processSlice(float& l, float& r, float typeKnob, float gateTime, double beatPhase, float sr) {
        // 16 Yamaha A-series / SU200 inspired 16-step rhythmic slice gate patterns
        static constexpr uint16_t PATTERNS[16] = {
            0b1010101010101010, // 0: Straight 8ths
            0b1111111111111111, // 1: Machine-gun 16ths
            0b1011011010110110, // 2: Syncopated House
            0b1101011011010100, // 3: Breakbeat Chop
            0b1001001010010010, // 4: Dotted 8th Trance
            0b0101010101010101, // 5: Offbeat Pump
            0b1110101011001010, // 6: Electro Stutter
            0b1000101010001110, // 7: Hip-Hop Pocket
            0b1100110010101111, // 8: Build-up Fill
            0b1010001010100110, // 9: Techno Groove
            0b1111000011110000, // 10: Half-bar Gate
            0b1001100110100110, // 11: Jungle Chop
            0b1101101101101101, // 12: Triplet Feel
            0b1010110010101110, // 13: 2-Step Garage
            0b1110011011100100, // 14: Acid Gate
            0b1001010010010111  // 15: Funk Syncopation
        };
        int patIdx = std::clamp((int)(typeKnob * 15.99f), 0, 15);
        double stepF = std::fmod(beatPhase * 4.0, 16.0);
        if (stepF < 0.0) stepF += 16.0;
        int step = (int)stepF;
        double inStep = stepF - step;

        bool stepOn = (PATTERNS[patIdx] >> (15 - step)) & 1;
        float duty = 0.08f + 0.88f * std::clamp(gateTime, 0.0f, 1.0f);
        // Subtle rhythmic downbeat accent (1.08x on beats 1/2/3/4)
        float accent = (step % 4 == 0) ? 1.06f : 0.94f;
        float target = (stepOn && inStep < duty) ? accent : 0.015f;

        // Crisp 2ms attack / 6ms release de-clicked gate envelope
        float coeff = (target > sliceEnv) ? (1.0f - std::exp(-1.0f / (0.002f * sr)))
                                          : (1.0f - std::exp(-1.0f / (0.006f * sr)));
        sliceEnv += coeff * (target - sliceEnv);
        l *= sliceEnv;
        r *= sliceEnv;
    }

    ResonantFilter filter;
    ResonantFilter techFilter;
    std::vector<float> delayBufL, delayBufR;
    std::vector<float> combBufL, combBufR;
    int delayWrite = 0, combWrite = 0;
    float lfoPhase = 0.0f;
    float shCounter = 0.0f, shHoldL = 0.0f, shHoldR = 0.0f;
    float dlyLpL = 0.0f, dlyLpR = 0.0f;
    float distLpL = 0.0f, distLpR = 0.0f;
    float distPreL = 0.0f, distPreR = 0.0f;
    float sliceEnv = 1.0f;
    float smoothedDelaySamp = 11025.0f;
};

// ---------------------------------------------------------------------------
// Offline Time-Stretch (for JOB -> TIME STRETCH: matches slave pad to master BPM)
// ---------------------------------------------------------------------------
inline void offlineTimeStretchSlot(SampleSlot& slot, float targetBpm) {
    if (!slot.hasData || slot.numFrames < 64) return;
    float srcBpm = std::clamp(slot.detectedBpm, 40.0f, 300.0f);
    float ratio = std::clamp(srcBpm / std::clamp(targetBpm, 60.0f, 240.0f), 0.4f, 2.5f);
    if (std::abs(ratio - 1.0f) < 0.005f) return;

    int ch = slot.stereo ? 2 : 1;
    int s0 = std::clamp(slot.startFrame, 0, slot.numFrames - 1);
    int s1 = std::clamp(slot.endFrame, s0 + 1, slot.numFrames);
    int srcLen = s1 - s0;
    int dstLen = std::max(64, (int)std::round(srcLen * ratio));

    // OLA Granular pitch-preserving time stretch (40ms Hann grains, 50% overlap)
    int grain = std::clamp((int)(slot.sampleRate * 0.042f), 256, 2048);
    int hopOut = grain / 2;
    std::vector<float> out((size_t)dstLen * ch, 0.0f);
    std::vector<float> norm((size_t)dstLen, 1e-6f);

    for (int outPos = 0; outPos < dstLen; outPos += hopOut) {
        int inCenter = (int)std::round((double)outPos / ratio);
        for (int i = 0; i < grain; ++i) {
            int oi = outPos + i;
            if (oi >= dstLen) break;
            float w = 0.5f * (1.0f - std::cos(TWO_PI_F * i / (float)(grain - 1)));
            int ii = s0 + ((inCenter + i) % srcLen);
            for (int c = 0; c < ch; ++c) {
                out[(size_t)oi * ch + c] += slot.pcm[(size_t)ii * ch + c] * w;
            }
            norm[oi] += w;
        }
    }
    for (int i = 0; i < dstLen; ++i) {
        for (int c = 0; c < ch; ++c) {
            out[(size_t)i * ch + c] /= norm[i];
        }
    }

    slot.pcm = std::move(out);
    slot.numFrames = dstLen;
    slot.startFrame = 0;
    slot.endFrame = dstLen;
    slot.detectedBpm = targetBpm;
    slot.updateFlashBytes();
}

// ---------------------------------------------------------------------------
// Synthesized 2000s Factory Demo Sample Bank (fits comfortably in 896 KB Flash!)
// ---------------------------------------------------------------------------
inline void populateFactoryDemoBank(std::array<SampleSlot, TOTAL_PADS>& pads) {
    constexpr float SR = 44100.0f;

    auto synthLoad = [&](int idx, const std::vector<float>& mono, SampleGrade grade, bool loop, bool gate, const char* name) {
        resampleToGrade(mono.data(), (int)mono.size(), 1, SR, grade, false, true, pads[idx]);
        pads[idx].loopMode = loop;
        pads[idx].gateMode = gate;
        pads[idx].reverseMode = false;
        pads[idx].padVolume = 105;
        pads[idx].label = name;
    };

    // Simple deterministic noise generator
    uint32_t seed = 0x50200U;
    auto randf = [&]() -> float {
        seed = seed * 1664525u + 1013904223u;
        return ((int32_t)(seed >> 8) / 8388608.0f) - 1.0f;
    };

    // Helper: 1-bar buffer at given BPM
    auto makeBar = [&](float bpm) {
        return std::vector<float>((size_t)std::round((4.0f * 60.0f / bpm) * SR), 0.0f);
    };

    auto addKick = [&](std::vector<float>& buf, float beatPos, float bpm, float amp = 0.92f) {
        int start = (int)std::round((beatPos * 60.0f / bpm) * SR);
        int len = (int)(0.26f * SR);
        float ph = 0.0f;
        for (int i = 0; i < len && start + i < (int)buf.size(); ++i) {
            float t = i / SR;
            float f = 48.0f + 135.0f * std::exp(-t * 36.0f);
            ph += TWO_PI_F * f / SR;
            float env = std::exp(-t * 11.0f);
            buf[start + i] += std::tanh(std::sin(ph) * 1.6f) * env * amp;
        }
    };

    auto addSnare = [&](std::vector<float>& buf, float beatPos, float bpm, float amp = 0.72f) {
        int start = (int)std::round((beatPos * 60.0f / bpm) * SR);
        int len = (int)(0.20f * SR);
        float ph = 0.0f;
        for (int i = 0; i < len && start + i < (int)buf.size(); ++i) {
            float t = i / SR;
            ph += TWO_PI_F * (185.0f + 60.0f * std::exp(-t * 45.0f)) / SR;
            float body = std::sin(ph) * std::exp(-t * 24.0f) * 0.55f;
            float noise = randf() * std::exp(-t * 17.0f) * 0.65f;
            buf[start + i] += (body + noise) * amp;
        }
    };

    auto addHat = [&](std::vector<float>& buf, float beatPos, float bpm, float decay, float amp = 0.36f) {
        int start = (int)std::round((beatPos * 60.0f / bpm) * SR);
        int len = (int)(decay * 3.5f * SR);
        float prev = 0.0f;
        for (int i = 0; i < len && start + i < (int)buf.size(); ++i) {
            float t = i / SR;
            float n = randf();
            float hp = n - prev * 0.88f;
            prev = n;
            buf[start + i] += hp * std::exp(-t / decay) * amp;
        }
    };

    // --- BANK A (Indices 0..7) ---
    // A-1: Classic Breakbeat Drum Loop (120 BPM, LOOP, STD)
    {
        float bpm = 120.0f;
        auto b = makeBar(bpm);
        addKick(b, 0.0f, bpm, 0.95f);
        addKick(b, 1.5f, bpm, 0.78f);
        addKick(b, 2.5f, bpm, 0.88f);
        addSnare(b, 1.0f, bpm, 0.78f);
        addSnare(b, 3.0f, bpm, 0.80f);
        addSnare(b, 3.75f, bpm, 0.42f);
        for (int s = 0; s < 8; ++s) addHat(b, s * 0.5f, bpm, (s % 2 == 1) ? 0.055f : 0.025f, 0.34f);
        synthLoad(0, b, GRADE_STD, true, false, "BRK120");
    }

    // A-2: Funky Acid House Bassline (126 BPM -> auto-syncs with A-1 in LOOP TR PLAY!)
    {
        float bpm = 126.0f;
        auto b = makeBar(bpm);
        const float notes[8] = { 55.0f, 55.0f, 65.41f, 55.0f, 73.42f, 55.0f, 82.41f, 73.42f }; // A1 minor acid
        float stepSec = (0.5f * 60.0f) / bpm;
        float ph = 0.0f, lp = 0.0f;
        for (int s = 0; s < 8; ++s) {
            int st = (int)(s * stepSec * SR);
            int ln = (int)(stepSec * 0.85f * SR);
            for (int i = 0; i < ln && st + i < (int)b.size(); ++i) {
                float t = i / SR;
                ph += notes[s] / SR;
                if (ph >= 1.0f) ph -= 1.0f;
                float saw = 2.0f * ph - 1.0f;
                float env = std::exp(-t * 9.5f);
                float cut = 0.06f + 0.35f * env;
                lp += cut * (saw - lp);
                b[st + i] += std::tanh(lp * 2.2f) * (0.25f + 0.75f * env) * 0.72f;
            }
        }
        synthLoad(1, b, GRADE_STD, true, false, "BAS126");
    }

    // A-3: Deep 2000s Minor 9th House Chord Loop (115 BPM -> tests tempo sync!)
    {
        float bpm = 115.0f;
        auto b = makeBar(bpm);
        const float chordBeats[3] = { 0.0f, 1.5f, 2.75f };
        const float freqs[4] = { 220.0f, 261.63f, 329.63f, 392.0f }; // Am7
        for (float cb : chordBeats) {
            int st = (int)((cb * 60.0f / bpm) * SR);
            int ln = (int)(0.42f * SR);
            for (int i = 0; i < ln && st + i < (int)b.size(); ++i) {
                float t = i / SR;
                float env = std::min(1.0f, t / 0.01f) * std::exp(-t * 6.5f);
                float sig = 0.0f;
                for (float f : freqs) sig += std::sin(TWO_PI_F * f * t) + 0.35f * std::sin(TWO_PI_F * f * 2.0f * t);
                b[st + i] += (sig * 0.16f) * env;
            }
        }
        synthLoad(2, b, GRADE_STD, true, false, "CHD115");
    }

    // A-4: Crisp Hi-Hat & Shaker Top Loop (128 BPM)
    {
        float bpm = 128.0f;
        auto b = makeBar(bpm);
        for (int s = 0; s < 16; ++s) {
            float amp = (s % 4 == 2) ? 0.58f : ((s % 2 == 0) ? 0.25f : 0.18f);
            float dec = (s % 4 == 2) ? 0.075f : 0.020f;
            addHat(b, s * 0.25f, bpm, dec, amp);
        }
        synthLoad(3, b, GRADE_STD, true, false, "HAT128");
    }

    // A-5: Iconic DJ Scratch "Yaaah!" Formant Synth Hit (HI 44.1kHz, 1SHOT — awesome on Ribbon Scratch!)
    {
        int len = (int)(0.75f * SR);
        std::vector<float> b(len, 0.0f);
        float ph = 0.0f;
        for (int i = 0; i < len; ++i) {
            float t = i / SR;
            float pitch = 195.0f + 95.0f * std::sin(t * 7.0f) * std::exp(-t * 2.0f);
            ph += pitch / SR;
            if (ph >= 1.0f) ph -= 1.0f;
            float saw = 2.0f * ph - 1.0f;
            // Two formant-like resonant peaks (680 Hz & 1450 Hz)
            float f1 = std::sin(TWO_PI_F * 680.0f * t) * saw;
            float f2 = std::sin(TWO_PI_F * 1450.0f * t) * saw * 0.6f;
            float env = std::min(1.0f, t / 0.015f) * std::exp(-t * 2.6f);
            b[i] = std::tanh((saw * 0.4f + f1 * 0.7f + f2 * 0.5f) * 1.5f) * env * 0.78f;
        }
        synthLoad(4, b, GRADE_STD, false, false, "SCRTCH");
    }

    // A-6: Punchy 808 Sub-Kick (1SHOT)
    {
        std::vector<float> b((size_t)(0.45f * SR), 0.0f);
        addKick(b, 0.0f, 120.0f, 0.98f);
        synthLoad(5, b, GRADE_STD, false, false, "KICK80");
    }

    // A-7: Crispy Lo-Fi Snare + Clap (1SHOT)
    {
        std::vector<float> b((size_t)(0.30f * SR), 0.0f);
        addSnare(b, 0.0f, 120.0f, 0.90f);
        synthLoad(6, b, GRADE_STD, false, false, "SNARE ");
    }

    // A-8: Classic 90s Rave Chord Stab (1SHOT)
    {
        int len = (int)(0.55f * SR);
        std::vector<float> b(len, 0.0f);
        const float freqs[4] = { 261.63f, 311.13f, 392.0f, 466.16f }; // Cm7
        for (int i = 0; i < len; ++i) {
            float t = i / SR;
            float env = std::min(1.0f, t / 0.005f) * std::exp(-t * 5.2f);
            float sig = 0.0f;
            for (float f : freqs) {
                float p1 = std::fmod(f * t, 1.0f) * 2.0f - 1.0f;
                float p2 = std::fmod(f * 1.007f * t, 1.0f) * 2.0f - 1.0f;
                sig += (p1 + p2) * 0.14f;
            }
            b[i] = std::tanh(sig * 1.4f) * env * 0.80f;
        }
        synthLoad(7, b, GRADE_STD, false, false, "STAB  ");
    }

    // --- BANK B (Indices 8..11): Alternate Performance Section ---
    // B-1: Driving Four-on-the-Floor Techno Beat (132 BPM, LONG)
    {
        float bpm = 132.0f;
        auto b = makeBar(bpm);
        for (int k = 0; k < 4; ++k) addKick(b, (float)k, bpm, 0.92f);
        addSnare(b, 1.0f, bpm, 0.58f);
        addSnare(b, 3.0f, bpm, 0.62f);
        for (int h = 0; h < 4; ++h) addHat(b, h + 0.5f, bpm, 0.08f, 0.45f);
        synthLoad(8, b, GRADE_LONG, true, false, "TCH132");
    }

    // B-2: Octave Electro Bass Loop (124 BPM, LONG)
    {
        float bpm = 124.0f;
        auto b = makeBar(bpm);
        float stepSec = (0.25f * 60.0f) / bpm;
        float ph = 0.0f;
        for (int s = 0; s < 16; ++s) {
            float f = (s % 2 == 0) ? 55.0f : 110.0f;
            if (s >= 12) f *= 1.1892f; // C
            int st = (int)(s * stepSec * SR);
            int ln = (int)(stepSec * 0.72f * SR);
            for (int i = 0; i < ln && st + i < (int)b.size(); ++i) {
                float t = i / SR;
                ph += f / SR;
                if (ph >= 1.0f) ph -= 1.0f;
                float sq = (ph < 0.5f) ? 1.0f : -1.0f;
                b[st + i] += sq * std::exp(-t * 14.0f) * 0.48f;
            }
        }
        synthLoad(9, b, GRADE_LONG, true, false, "ELC124");
    }

    // B-3: Trance Pluck Arp Loop (120 BPM, LONG)
    {
        float bpm = 120.0f;
        auto b = makeBar(bpm);
        const float arp[8] = { 440.0f, 523.25f, 659.25f, 783.99f, 659.25f, 523.25f, 587.33f, 659.25f };
        float stepSec = (0.5f * 60.0f) / bpm;
        for (int s = 0; s < 8; ++s) {
            int st = (int)(s * stepSec * SR);
            int ln = (int)(stepSec * 0.9f * SR);
            for (int i = 0; i < ln && st + i < (int)b.size(); ++i) {
                float t = i / SR;
                float env = std::exp(-t * 11.0f);
                float sig = std::sin(TWO_PI_F * arp[s] * t) + 0.4f * std::sin(TWO_PI_F * arp[s] * 2.0f * t);
                b[st + i] += sig * env * 0.36f;
            }
        }
        synthLoad(10, b, GRADE_LONG, true, false, "ARP120");
    }

    // B-4: Rimshot Perc Groove (122 BPM, LONG)
    {
        float bpm = 122.0f;
        auto b = makeBar(bpm);
        const float hits[6] = { 0.0f, 0.75f, 1.5f, 2.25f, 3.0f, 3.5f };
        for (float hb : hits) {
            int st = (int)((hb * 60.0f / bpm) * SR);
            int ln = (int)(0.055f * SR);
            for (int i = 0; i < ln && st + i < (int)b.size(); ++i) {
                float t = i / SR;
                float sig = std::sin(TWO_PI_F * 520.0f * t) * 0.6f + std::sin(TWO_PI_F * 1180.0f * t) * 0.4f;
                b[st + i] += sig * std::exp(-t * 65.0f) * 0.72f;
            }
        }
        synthLoad(11, b, GRADE_LONG, true, false, "PRC122");
    }
}

} // namespace su200
