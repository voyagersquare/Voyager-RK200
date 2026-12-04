#pragma once
#include "su200_types.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <fstream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace su200 {

// Cross-platform UTF-8 file opener (fixes Windows ANSI/CP1250 failure on Unicode paths like Skladište / čćđšž!)
inline FILE* openFileUtf8(const std::string& utf8Path, bool writeMode) {
#ifdef _WIN32
    if (utf8Path.empty()) return nullptr;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8Path.c_str(), (int)utf8Path.size(), nullptr, 0);
    if (wlen <= 0) return nullptr;
    std::wstring wpath(wlen, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8Path.c_str(), (int)utf8Path.size(), wpath.data(), wlen);
    return _wfopen(wpath.c_str(), writeMode ? L"wb" : L"rb");
#else
    return std::fopen(utf8Path.c_str(), writeMode ? "wb" : "rb");
#endif
}

// Authentic IMA/Yamaha-style 4-bit ADPCM codec for genuine RK-200 lo-fi compression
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

// Universal WAV RIFF / RF64 loader (UTF-8 Unicode paths + 8/16/24/32-bit PCM + 32/64-bit Float + WAVE_FORMAT_EXTENSIBLE)
inline bool loadWavFile(const std::string& path, std::vector<float>& outPcm, int& outFrames, int& outChannels, float& outSampleRate) {
    FILE* f = openFileUtf8(path, false);
    if (!f) return false;

    // Read entire file safely into memory (supports RF64, non-standard chunk ordering & streaming sizes!)
    std::fseek(f, 0, SEEK_END);
    long fsz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (fsz < 44 || fsz > 256 * 1024 * 1024) {
        std::fclose(f);
        return false;
    }
    std::vector<uint8_t> bytes((size_t)fsz);
    size_t got = std::fread(bytes.data(), 1, (size_t)fsz, f);
    std::fclose(f);
    if (got < 44) return false;
    bytes.resize(got);

    // Check RIFF or RF64 + WAVE
    bool isRiff = (std::memcmp(bytes.data(), "RIFF", 4) == 0);
    bool isRf64 = (std::memcmp(bytes.data(), "RF64", 4) == 0);
    if ((!isRiff && !isRf64) || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
        return false;

    auto readU16 = [&](size_t off) -> uint16_t {
        uint16_t v = 0;
        std::memcpy(&v, bytes.data() + off, 2);
        return v;
    };
    auto readU32 = [&](size_t off) -> uint32_t {
        uint32_t v = 0;
        std::memcpy(&v, bytes.data() + off, 4);
        return v;
    };
    auto readU64 = [&](size_t off) -> uint64_t {
        uint64_t v = 0;
        std::memcpy(&v, bytes.data() + off, 8);
        return v;
    };

    uint16_t audioFormat = 0, numChannels = 0, bitsPerSample = 0;
    uint32_t sampleRate = 44100;
    uint64_t rf64DataSize = 0;
    size_t dataOffset = 0;
    size_t dataLength = 0;
    bool haveFmt = false;
    bool haveData = false;

    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const char* cid = reinterpret_cast<const char*>(bytes.data() + pos);
        uint32_t csize = readU32(pos + 4);
        size_t payload = pos + 8;

        if (std::memcmp(cid, "ds64", 4) == 0 && csize >= 24 && payload + 24 <= bytes.size()) {
            rf64DataSize = readU64(payload + 8);
        } else if (std::memcmp(cid, "fmt ", 4) == 0 && csize >= 16 && payload + 16 <= bytes.size()) {
            audioFormat   = readU16(payload + 0);
            numChannels   = readU16(payload + 2);
            sampleRate    = readU32(payload + 4);
            bitsPerSample = readU16(payload + 14);
            // WAVE_FORMAT_EXTENSIBLE (0xFFFE): real format tag (1=PCM, 3=IEEE Float) is first 2 bytes of SubFormat GUID at offset 24!
            if (audioFormat == 0xFFFE && csize >= 40 && payload + 40 <= bytes.size()) {
                uint16_t subTag = readU16(payload + 24);
                audioFormat = subTag;
            }
            haveFmt = true;
        } else if (std::memcmp(cid, "data", 4) == 0) {
            dataOffset = payload;
            uint64_t sz = (csize == 0xFFFFFFFFu && rf64DataSize > 0) ? rf64DataSize : (uint64_t)csize;
            size_t rem = (payload < bytes.size()) ? (bytes.size() - payload) : 0;
            dataLength = (size_t)std::min<uint64_t>(sz, (uint64_t)rem);
            haveData = (dataLength > 0);
        }

        uint64_t step = (uint64_t)csize + ((uint64_t)csize & 1u);
        if (payload + step > bytes.size() || step > bytes.size()) break;
        pos = payload + (size_t)step;
    }

    if (!haveFmt || !haveData || numChannels == 0 || (audioFormat != 1 && audioFormat != 3))
        return false;

    int bytesPerSample = bitsPerSample / 8;
    if (bytesPerSample <= 0) return false;
    size_t frameStride = (size_t)numChannels * (size_t)bytesPerSample;
    if (frameStride == 0) return false;

    outFrames = (int)(dataLength / frameStride);
    if (outFrames <= 0) return false;

    outChannels = std::min((int)numChannels, 2);
    outSampleRate = (sampleRate > 0) ? (float)sampleRate : 44100.0f;
    outPcm.resize((size_t)outFrames * outChannels);

    const uint8_t* p = bytes.data() + dataOffset;
    for (int fr = 0; fr < outFrames; ++fr) {
        for (int ch = 0; ch < numChannels; ++ch) {
            float val = 0.0f;
            const uint8_t* sp = p + ((size_t)fr * numChannels + ch) * bytesPerSample;
            if (audioFormat == 3 && bitsPerSample == 32) {
                std::memcpy(&val, sp, 4);
            } else if (audioFormat == 3 && bitsPerSample == 64) {
                double dv = 0.0;
                std::memcpy(&dv, sp, 8);
                val = (float)dv;
            } else if (audioFormat == 1 && bitsPerSample == 32) {
                int32_t s = 0;
                std::memcpy(&s, sp, 4);
                val = (float)((double)s / 2147483648.0);
            } else if (bitsPerSample == 24) {
                int32_t s = (sp[0]) | (sp[1] << 8) | (sp[2] << 16);
                if (s & 0x800000) s |= ~0xFFFFFF;
                val = s / 8388608.0f;
            } else if (bitsPerSample == 16) {
                int16_t s = 0;
                std::memcpy(&s, sp, 2);
                val = s / 32768.0f;
            } else if (bitsPerSample == 8) {
                val = ((int)sp[0] - 128) / 128.0f;
            }
            if (!std::isfinite(val)) val = 0.0f;
            if (ch < outChannels) {
                outPcm[(size_t)fr * outChannels + ch] = std::clamp(val, -1.0f, 1.0f);
            }
        }
    }
    return outFrames > 0;
}

// Standard 16-bit PCM WAV writer (UTF-8 Unicode safe on Windows!)
inline bool saveWavFile(const std::string& path, const SampleSlot& slot) {
    if (!slot.hasData || slot.numFrames <= 0) return false;
    FILE* f = openFileUtf8(path, true);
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

    std::fwrite("RIFF", 1, 4, f);
    std::fwrite(&riffSize, 4, 1, f);
    std::fwrite("WAVE", 1, 4, f);
    std::fwrite("fmt ", 1, 4, f);
    std::fwrite(&fmtSize, 4, 1, f);
    std::fwrite(&pcmFmt, 2, 1, f);
    std::fwrite(&ch, 2, 1, f);
    std::fwrite(&sr, 4, 1, f);
    std::fwrite(&byteRate, 4, 1, f);
    std::fwrite(&blockAlign, 2, 1, f);
    std::fwrite(&bps, 2, 1, f);
    std::fwrite("data", 1, 4, f);
    std::fwrite(&dataBytes, 4, 1, f);

    std::vector<int16_t> out16((size_t)frames * ch);
    for (int i = 0; i < frames; ++i) {
        for (int c = 0; c < ch; ++c) {
            float v = slot.pcm[(size_t)(s0 + i) * ch + c];
            out16[(size_t)i * ch + c] = (int16_t)std::clamp(v * 32767.0f, -32768.0f, 32767.0f);
        }
    }
    size_t written = std::fwrite(out16.data(), 2, out16.size(), f);
    std::fclose(f);
    return written == out16.size();
}

} // namespace su200
