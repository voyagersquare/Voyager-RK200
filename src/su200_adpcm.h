#pragma once
#include "su200_types.h"
#include <fstream>
#include <cstring>
#include <cmath>

namespace su200 {

// Authentic IMA/Yamaha-style 4-bit ADPCM codec for genuine SU200 lo-fi compression
// and compact 896 KB Flash memory storage.
class AdpcmCodec {
public:
    static constexpr int INDEX_TABLE[16] = {
        -1, -1, -1, -1, 2, 4, 6, 8,
        -1, -1, -1, -1, 2, 4, 6, 8
    };
    static constexpr int STEP_TABLE[89] = {
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
        34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
        157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
        724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
        3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
        15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
    };

    static std::vector<uint8_t> encode(const float* samples, size_t count) {
        std::vector<uint8_t> out((count + 1) / 2, 0);
        int pred = 0;
        int idx = 0;
        for (size_t i = 0; i < count; ++i) {
            int s = (int)std::clamp(samples[i] * 32767.0f, -32768.0f, 32767.0f);
            int step = STEP_TABLE[idx];
            int diff = s - pred;
            int nibble = 0;
            if (diff < 0) {
                nibble = 8;
                diff = -diff;
            }
            int delta = step >> 3;
            if (diff >= step) { nibble |= 4; diff -= step; delta += step; }
            step >>= 1;
            if (diff >= step) { nibble |= 2; diff -= step; delta += step; }
            step >>= 1;
            if (diff >= step) { nibble |= 1; delta += step; }

            if (nibble & 8) pred -= delta;
            else            pred += delta;
            pred = std::clamp(pred, -32768, 32767);
            idx = std::clamp(idx + INDEX_TABLE[nibble], 0, 88);

            if ((i & 1) == 0) out[i >> 1] = (uint8_t)(nibble & 0x0F);
            else              out[i >> 1] |= (uint8_t)((nibble & 0x0F) << 4);
        }
        return out;
    }

    static std::vector<float> decode(const uint8_t* data, size_t sampleCount) {
        std::vector<float> out(sampleCount, 0.0f);
        int pred = 0;
        int idx = 0;
        for (size_t i = 0; i < sampleCount; ++i) {
            uint8_t b = data[i >> 1];
            int nibble = ((i & 1) == 0) ? (b & 0x0F) : ((b >> 4) & 0x0F);
            int step = STEP_TABLE[idx];
            int delta = step >> 3;
            if (nibble & 4) delta += step;
            if (nibble & 2) delta += (step >> 1);
            if (nibble & 1) delta += (step >> 2);
            if (nibble & 8) pred -= delta;
            else            pred += delta;
            pred = std::clamp(pred, -32768, 32767);
            idx = std::clamp(idx + INDEX_TABLE[nibble], 0, 88);
            out[i] = pred / 32768.0f;
        }
        return out;
    }

    // Quantize float buffer through authentic 4-bit ADPCM round-trip
    static void applyAuthenticAdpcmColor(std::vector<float>& pcm, bool stereo) {
        if (pcm.empty()) return;
        if (!stereo) {
            auto enc = encode(pcm.data(), pcm.size());
            pcm = decode(enc.data(), pcm.size());
        } else {
            size_t frames = pcm.size() / 2;
            std::vector<float> l(frames), r(frames);
            for (size_t i = 0; i < frames; ++i) {
                l[i] = pcm[i * 2];
                r[i] = pcm[i * 2 + 1];
            }
            auto el = encode(l.data(), frames);
            auto er = encode(r.data(), frames);
            l = decode(el.data(), frames);
            r = decode(er.data(), frames);
            for (size_t i = 0; i < frames; ++i) {
                pcm[i * 2] = l[i];
                pcm[i * 2 + 1] = r[i];
            }
        }
    }
};

// Resample float buffer to target grade sample rate with gentle anti-aliasing LPF
inline void resampleToGrade(
    const float* srcPcm, int srcFrames, int srcChannels, float srcRate,
    SampleGrade targetGrade, bool targetStereo, bool applyAdpcm,
    SampleSlot& dstSlot
) {
    float dstRate = gradeSampleRate(targetGrade);
    int dstFrames = std::max(1, (int)std::round((double)srcFrames * dstRate / srcRate));
    int dstCh = targetStereo ? 2 : 1;

    // Gentle 1-pole pre-filter when downsampling to prevent harsh aliasing
    float ratio = dstRate / srcRate;
    std::vector<float> filtered(srcFrames * dstCh, 0.0f);
    float lpL = 0.0f, lpR = 0.0f;
    float alpha = (ratio < 0.99f) ? std::clamp(ratio * 0.85f, 0.05f, 1.0f) : 1.0f;

    for (int i = 0; i < srcFrames; ++i) {
        float l = srcPcm[i * srcChannels];
        float r = (srcChannels >= 2) ? srcPcm[i * srcChannels + 1] : l;
        lpL += alpha * (l - lpL);
        lpR += alpha * (r - lpR);
        if (targetStereo) {
            filtered[i * 2]     = lpL;
            filtered[i * 2 + 1] = lpR;
        } else {
            filtered[i] = 0.5f * (lpL + lpR);
        }
    }

    dstSlot.pcm.resize(dstFrames * dstCh);
    double step = (double)srcFrames / (double)dstFrames;
    for (int i = 0; i < dstFrames; ++i) {
        double pos = i * step;
        int i0 = std::min((int)pos, srcFrames - 1);
        int i1 = std::min(i0 + 1, srcFrames - 1);
        float frac = (float)(pos - i0);
        for (int c = 0; c < dstCh; ++c) {
            float s0 = filtered[i0 * dstCh + c];
            float s1 = filtered[i1 * dstCh + c];
            dstSlot.pcm[i * dstCh + c] = s0 + (s1 - s0) * frac;
        }
    }

    if (applyAdpcm) {
        AdpcmCodec::applyAuthenticAdpcmColor(dstSlot.pcm, targetStereo);
    }

    dstSlot.hasData     = true;
    dstSlot.stereo      = targetStereo;
    dstSlot.grade       = targetGrade;
    dstSlot.sampleRate  = dstRate;
    dstSlot.numFrames   = dstFrames;
    dstSlot.startFrame  = 0;
    dstSlot.endFrame    = dstFrames;
    dstSlot.recalculateBpm();
    dstSlot.updateFlashBytes();
}

// Standard WAV RIFF loader (supports 8/16/24-bit PCM & 32-bit IEEE float)
inline bool loadWavFile(const std::string& path, std::vector<float>& outPcm, int& outFrames, int& outChannels, float& outSampleRate) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;

    char riff[4];
    uint32_t fileSize = 0;
    char wave[4];
    f.read(riff, 4);
    f.read(reinterpret_cast<char*>(&fileSize), 4);
    f.read(wave, 4);
    if (std::memcmp(riff, "RIFF", 4) != 0 || std::memcmp(wave, "WAVE", 4) != 0)
        return false;

    uint16_t audioFormat = 0, numChannels = 0, bitsPerSample = 0;
    uint32_t sampleRate = 44100;
    std::vector<uint8_t> rawData;

    while (f && !f.eof()) {
        char chunkId[4];
        uint32_t chunkSize = 0;
        f.read(chunkId, 4);
        f.read(reinterpret_cast<char*>(&chunkSize), 4);
        if (!f) break;

        if (std::memcmp(chunkId, "fmt ", 4) == 0) {
            uint32_t byteRate = 0;
            uint16_t blockAlign = 0;
            f.read(reinterpret_cast<char*>(&audioFormat), 2);
            f.read(reinterpret_cast<char*>(&numChannels), 2);
            f.read(reinterpret_cast<char*>(&sampleRate), 4);
            f.read(reinterpret_cast<char*>(&byteRate), 4);
            f.read(reinterpret_cast<char*>(&blockAlign), 2);
            f.read(reinterpret_cast<char*>(&bitsPerSample), 2);
            if (chunkSize > 16) f.seekg(chunkSize - 16, std::ios::cur);
        } else if (std::memcmp(chunkId, "data", 4) == 0) {
            rawData.resize(chunkSize);
            f.read(reinterpret_cast<char*>(rawData.data()), chunkSize);
        } else {
            f.seekg(chunkSize + (chunkSize & 1), std::ios::cur);
        }
    }

    if (rawData.empty() || numChannels == 0 || (audioFormat != 1 && audioFormat != 3))
        return false;

    int bytesPerSample = bitsPerSample / 8;
    if (bytesPerSample <= 0) return false;
    int totalSamples = (int)(rawData.size() / bytesPerSample);
    outFrames = totalSamples / numChannels;
    outChannels = std::min((int)numChannels, 2);
    outSampleRate = (float)sampleRate;
    outPcm.resize((size_t)outFrames * outChannels);

    const uint8_t* p = rawData.data();
    for (int fr = 0; fr < outFrames; ++fr) {
        for (int ch = 0; ch < numChannels; ++ch) {
            float val = 0.0f;
            const uint8_t* sp = p + ((size_t)fr * numChannels + ch) * bytesPerSample;
            if (audioFormat == 3 && bitsPerSample == 32) {
                std::memcpy(&val, sp, 4);
            } else if (bitsPerSample == 16) {
                int16_t s = 0;
                std::memcpy(&s, sp, 2);
                val = s / 32768.0f;
            } else if (bitsPerSample == 24) {
                int32_t s = (sp[0]) | (sp[1] << 8) | (sp[2] << 16);
                if (s & 0x800000) s |= ~0xFFFFFF;
                val = s / 8388608.0f;
            } else if (bitsPerSample == 8) {
                val = ((int)sp[0] - 128) / 128.0f;
            }
            if (ch < outChannels) {
                outPcm[(size_t)fr * outChannels + ch] = std::clamp(val, -1.0f, 1.0f);
            }
        }
    }
    return outFrames > 0;
}

// Standard 16-bit PCM WAV writer (for SmartMedia Card SAVE export)
inline bool saveWavFile(const std::string& path, const SampleSlot& slot) {
    if (!slot.hasData || slot.numFrames <= 0) return false;
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;

    int s0 = std::clamp(slot.startFrame, 0, slot.numFrames - 1);
    int s1 = std::clamp(slot.endFrame, s0 + 1, slot.numFrames);
    int frames = s1 - s0;
    uint16_t ch = slot.stereo ? 2 : 1;
    uint32_t sr = (uint32_t)std::round(slot.sampleRate);
    uint16_t bps = 16;
    uint32_t dataBytes = (uint32_t)frames * ch * 2;
    uint32_t riffSize = 36 + dataBytes;
    uint32_t byteRate = sr * ch * 2;
    uint16_t blockAlign = ch * 2;
    uint32_t fmtSize = 16;
    uint16_t pcmFmt = 1;

    f.write("RIFF", 4);
    f.write(reinterpret_cast<const char*>(&riffSize), 4);
    f.write("WAVE", 4);
    f.write("fmt ", 4);
    f.write(reinterpret_cast<const char*>(&fmtSize), 4);
    f.write(reinterpret_cast<const char*>(&pcmFmt), 2);
    f.write(reinterpret_cast<const char*>(&ch), 2);
    f.write(reinterpret_cast<const char*>(&sr), 4);
    f.write(reinterpret_cast<const char*>(&byteRate), 4);
    f.write(reinterpret_cast<const char*>(&blockAlign), 2);
    f.write(reinterpret_cast<const char*>(&bps), 2);
    f.write("data", 4);
    f.write(reinterpret_cast<const char*>(&dataBytes), 4);

    for (int i = s0; i < s1; ++i) {
        for (int c = 0; c < ch; ++c) {
            float v = slot.pcm[(size_t)i * ch + c];
            int16_t sv = (int16_t)std::clamp(v * 32767.0f, -32768.0f, 32767.0f);
            f.write(reinterpret_cast<const char*>(&sv), 2);
        }
    }
    return (bool)f;
}

} // namespace su200
