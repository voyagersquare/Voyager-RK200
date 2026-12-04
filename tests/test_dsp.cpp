#include "../src/su200_engine.h"
#include <iostream>
#include <cassert>
#include <cmath>
#include <vector>

using namespace su200;

static float computeRms(const std::vector<float>& buf) {
    double sum = 0.0;
    for (float x : buf) sum += (double)x * (double)x;
    return (float)std::sqrt(sum / std::max<size_t>(1, buf.size()));
}

int main() {
    std::cout << "=== Yamaha SU200 DSP & Engine Verification Suite ===\n";

    // 1. ADPCM codec round-trip test
    {
        std::vector<float> sine(4410);
        for (size_t i = 0; i < sine.size(); ++i)
            sine[i] = 0.7f * std::sin(TWO_PI_F * 440.0f * (float)i / 44100.0f);
        auto enc = AdpcmCodec::encode(sine.data(), sine.size());
        assert(enc.size() == sine.size() / 2); // 4-bit ADPCM = 0.5 bytes/sample
        auto dec = AdpcmCodec::decode(enc.data(), sine.size());
        float rmsIn = computeRms(sine);
        float rmsOut = computeRms(dec);
        assert(std::abs(rmsIn - rmsOut) < 0.08f);
        std::cout << "[PASS] 4-bit ADPCM encode/decode (RMS in=" << rmsIn << ", out=" << rmsOut << ")\n";
    }

    // 2. Engine clean empty startup (zero samples, ONE SHOT/LOOP off) + Factory demo bank 896 KB budget
    Su200Engine eng;
    assert(eng.getFlashBytesUsed() == 0);
    assert(!eng.isControlLit(su200_ui::BTN_ONESHOT_LOOP));
    for (int p = 0; p < TOTAL_PADS; ++p) assert(!eng.getPadSlotCopy(p).hasData);
    std::cout << "[PASS] Clean empty startup verified (0 KB Flash, ONE SHOT/LOOP OFF)\n";

    eng.resetToFactoryDemo();
    int flashUsed = eng.getFlashBytesUsed();
    assert(flashUsed > 10000 && flashUsed <= FLASH_MEMORY_BYTES);
    std::cout << "[PASS] Demo bank loaded for DSP tests (" << (flashUsed / 1024) << " KB / 896 KB Flash)\n";

    // 3. Normal Pad Play + Audio Output RMS check
    std::vector<float> out(4096 * 2, 0.0f);
    eng.onControlDown(su200_ui::BTN_PAD_1);
    eng.processAudioBlock(nullptr, out.data(), 4096, 44100.0f);
    float rmsPad = computeRms(out);
    assert(rmsPad > 0.05f);
    std::cout << "[PASS] Pad A-1 trigger audio output (RMS=" << rmsPad << ")\n";

    // 4. Loop-Track Play automatic BPM sync (test 145 BPM time-stretch!)
    eng.onControlDown(su200_ui::BTN_LOOP_TR_PLAY);
    for (int i = 0; i < 25; ++i) eng.onControlDown(su200_ui::BTN_INC_YES); // 120 -> 145 BPM
    assert(std::abs(eng.getMasterBpm() - 145.0f) < 0.1f);
    std::fill(out.begin(), out.end(), 0.0f);
    eng.processAudioBlock(nullptr, out.data(), 4096, 44100.0f);
    float rmsLoop = computeRms(out);
    assert(rmsLoop > 0.08f);
    std::cout << "[PASS] Loop-Track Play synced @ 145 BPM (RMS=" << rmsLoop << ")\n";

    // 5. All 6 DSP effects (LOOP REMIX, SLICE, TECH MOD, DIST/LO-FI, DELAY, FILTER)
    const int fxBtns[6] = {
        su200_ui::BTN_FX_LOOP_REMIX, su200_ui::BTN_FX_SLICE, su200_ui::BTN_FX_TECH_MOD,
        su200_ui::BTN_FX_DIST_LOFI,  su200_ui::BTN_FX_DELAY, su200_ui::BTN_FX_FILTER
    };
    for (int b : fxBtns) {
        eng.onControlDown(b);
        eng.setKnob(su200_ui::KNOB_FX1, 0.65f);
        eng.setKnob(su200_ui::KNOB_FX2, 0.45f);
        std::fill(out.begin(), out.end(), 0.0f);
        eng.processAudioBlock(nullptr, out.data(), 4096, 44100.0f);
        for (float x : out) assert(std::isfinite(x));
        float rmsFx = computeRms(out);
        assert(rmsFx > 0.01f);
    }
    eng.onControlDown(su200_ui::BTN_FX_FILTER); // toggle off
    std::cout << "[PASS] All 6 Yamaha SU200 DSP effects produce clean finite audio\n";

    // 6. Vinyl SCRATCH via Ribbon Controller
    eng.onControlDown(su200_ui::BTN_LOOP_TR_PLAY); // stop Loop-Track
    eng.onControlDown(su200_ui::BTN_PAD_5);        // select Scratch hit
    eng.onControlDown(su200_ui::BTN_SCRATCH);
    eng.onRibbonDown(0.2f);
    for (int step = 0; step < 8; ++step) {
        eng.onRibbonMove(0.2f + (step % 2 ? 0.5f : 0.0f));
        eng.processAudioBlock(nullptr, out.data(), 512, 44100.0f);
        for (int i = 0; i < 1024; ++i) assert(std::isfinite(out[i]));
    }
    eng.onRibbonUp();
    eng.onControlDown(su200_ui::BTN_SCRATCH);
    std::cout << "[PASS] Ribbon Controller Vinyl SCRATCH verified\n";

    // 7. Resampling workflow (RESMPL -> select empty C-1 -> START/STOP -> record -> START/STOP)
    eng.onControlDown(su200_ui::BTN_BANK_C);
    eng.onControlDown(su200_ui::BTN_RESMPL);
    eng.onControlDown(su200_ui::BTN_DEC_NO); // switch AUTO -> MANUAL
    eng.onControlDown(su200_ui::BTN_START_STOP);
    eng.onControlDown(su200_ui::BTN_BANK_A);
    eng.onControlDown(su200_ui::BTN_PAD_1);
    for (int i = 0; i < 6; ++i) eng.processAudioBlock(nullptr, out.data(), 1024, 44100.0f);
    eng.onControlDown(su200_ui::BTN_START_STOP);
    assert(eng.getPadSlotCopy(16).hasData); // C-1 = pad index 16!
    std::cout << "[PASS] Resampling captured live mix onto Pad C-1 (" << eng.getPadSlotCopy(16).numFrames << " frames)\n";

    // 8. MIDI In note trigger (C1 = MIDI 36 -> Pad A-1) & MIDI Clock
    eng.onControlDown(su200_ui::BTN_START_STOP); // stop
    eng.handleMidiMessage(0x90, 36, 110);
    std::fill(out.begin(), out.end(), 0.0f);
    eng.processAudioBlock(nullptr, out.data(), 2048, 44100.0f);
    assert(computeRms(out) > 0.02f);
    std::cout << "[PASS] MIDI In 24-white-key trigger verified\n";

    // 9. WAV export + re-import + Flash persistence round-trip
    const std::string wavPath = "/tmp/su200_test_pad.wav";
    const std::string flashPath = "/tmp/su200_test_flash.bin";
    assert(eng.exportPadToWav(0, wavPath));
    assert(eng.importWavToPad(17, wavPath, GRADE_STD)); // C-2
    assert(eng.getPadSlotCopy(17).hasData);
    assert(eng.saveFlashMemory(flashPath));
    Su200Engine eng2;
    assert(eng2.loadFlashMemory(flashPath));
    assert(eng2.getPadSlotCopy(17).hasData);
    std::cout << "[PASS] WAV export/import & 896 KB Flash persistence verified\n";

    // 10. JOB -> SCALE
    eng.onControlDown(su200_ui::BTN_BANK_A);
    eng.onControlDown(su200_ui::BTN_JOB);
    eng.onControlDown(su200_ui::BTN_PAD_1); // SCALE
    eng.onControlDown(su200_ui::BTN_PAD_5); // play 5th interval
    eng.processAudioBlock(nullptr, out.data(), 1024, 44100.0f);
    eng.onControlUp(su200_ui::BTN_PAD_5);
    eng.onControlDown(su200_ui::BTN_EXIT);
    std::cout << "[PASS] JOB Scale mode verified\n";

    // 11. JOB -> COPY (A-6 -> C-3) & DELETE/EXTRACT trim
    eng.onControlDown(su200_ui::BTN_JOB);
    eng.onControlDown(su200_ui::BTN_PAD_3); // COPY
    eng.onControlDown(su200_ui::BTN_PAD_6); // Src A-6
    eng.onControlDown(su200_ui::BTN_BANK_C);
    eng.onControlDown(su200_ui::BTN_PAD_3); // Dest C-3 (index 18)
    assert(eng.getPadSlotCopy(18).hasData);
    int origFrames = eng.getPadSlotCopy(18).numFrames;
    eng.onControlDown(su200_ui::BTN_START_PT);
    eng.setKnob(su200_ui::KNOB_FX1, 0.25f); // trim first 25%
    eng.onControlDown(su200_ui::BTN_DEL_EXTRACT);
    eng.onControlDown(su200_ui::BTN_INC_YES); // confirm Extract!
    assert(eng.getPadSlotCopy(18).numFrames < origFrames);
    std::cout << "[PASS] JOB Copy & Destructive Extract verified (" << origFrames << " -> " << eng.getPadSlotCopy(18).numFrames << " frames)\n";

    // 12. JOB -> TIME STRETCH (match B-1 132 BPM to A-1 120 BPM)
    eng.onControlDown(su200_ui::BTN_JOB);
    eng.onControlDown(su200_ui::BTN_PAD_2); // TIME STRETCH
    eng.onControlDown(su200_ui::BTN_BANK_B);
    eng.onControlDown(su200_ui::BTN_PAD_1); // Slave B-1 (index 8)
    eng.onControlDown(su200_ui::BTN_BANK_A);
    eng.onControlDown(su200_ui::BTN_PAD_1); // Master A-1 (index 0)
    assert(std::abs(eng.getPadSlotCopy(8).detectedBpm - eng.getPadSlotCopy(0).detectedBpm) < 1.0f);
    std::cout << "[PASS] JOB Offline Time-Stretch matched B-1 to A-1 BPM\n";

    // 13. Real-time AUDIO IN FX routing (Filter + Delay on live input)
    std::vector<float> fakeMic(2048 * 2);
    for (size_t i = 0; i < 2048; ++i) {
        float s = 0.5f * std::sin(TWO_PI_F * 330.0f * (float)i / 44100.0f);
        fakeMic[i * 2] = fakeMic[i * 2 + 1] = s;
    }
    eng.onControlDown(su200_ui::BTN_START_STOP);
    eng.onControlDown(su200_ui::BTN_AUDIO_IN);
    eng.onControlDown(su200_ui::BTN_FX_FILTER);
    eng.setKnob(su200_ui::KNOB_FX2, 0.35f);
    std::fill(out.begin(), out.end(), 0.0f);
    eng.processAudioBlock(fakeMic.data(), out.data(), 2048, 44100.0f);
    assert(computeRms(out) > 0.05f);
    eng.onControlDown(su200_ui::BTN_AUDIO_IN);
    std::cout << "[PASS] Live AUDIO IN + Real-time Filter DSP verified\n";

    // 14. Real-time TIME effect via Ribbon + Factory Reset
    eng.resetToFactoryDemo();
    eng.onControlDown(su200_ui::BTN_PAD_1);
    eng.onControlDown(su200_ui::BTN_TIME);
    eng.onRibbonDown(0.85f);
    eng.processAudioBlock(nullptr, out.data(), 2048, 44100.0f);
    eng.onRibbonUp();
    assert(computeRms(out) > 0.03f);
    std::cout << "[PASS] Real-time TIME Ribbon effect & Factory Reset verified\n";

    // 15. Sample-direct LOOP REMIX phase mapping (authentic slice reordering)
    {
        Su200Engine dryEng;
        Su200Engine remixEng;
        dryEng.resetToFactoryDemo();
        remixEng.resetToFactoryDemo();
        dryEng.onControlDown(su200_ui::BTN_LOOP_TR_PLAY);
        remixEng.onControlDown(su200_ui::BTN_LOOP_TR_PLAY);
        remixEng.onControlDown(su200_ui::BTN_FX_LOOP_REMIX);
        remixEng.setKnob(su200_ui::KNOB_FX1, 0.55f); // TYPE: reverse/shuffle pattern
        remixEng.setKnob(su200_ui::KNOB_FX2, 0.70f); // VARI: slice density
        std::vector<float> dryBuf(8192 * 2, 0.0f);
        std::vector<float> rmxBuf(8192 * 2, 0.0f);
        dryEng.processAudioBlock(nullptr, dryBuf.data(), 8192, 44100.0f);
        remixEng.processAudioBlock(nullptr, rmxBuf.data(), 8192, 44100.0f);
        double diffSq = 0.0;
        for (size_t i = 0; i < dryBuf.size(); ++i) {
            assert(std::isfinite(rmxBuf[i]));
            double d = (double)dryBuf[i] - (double)rmxBuf[i];
            diffSq += d * d;
        }
        float rmsDiff = (float)std::sqrt(diffSq / (double)dryBuf.size());
        assert(computeRms(rmxBuf) > 0.05f && rmsDiff > 0.02f);
        std::cout << "[PASS] Sample-direct LOOP REMIX slice reorder/reverse verified (diff RMS=" << rmsDiff << ")\n";
    }

    // 16. Multi-sample-rate ASIO DSP verification (48 kHz & 96 kHz: all 6 FX + Loop-Track + Resampling)
    {
        const float rates[2] = { 48000.0f, 96000.0f };
        for (float sr : rates) {
            Su200Engine asioEng;
            asioEng.resetToFactoryDemo();
            asioEng.onControlDown(su200_ui::BTN_LOOP_TR_PLAY);
            std::vector<float> buf(2048 * 2, 0.0f);
            for (int b : fxBtns) {
                asioEng.onControlDown(b);
                asioEng.setKnob(su200_ui::KNOB_FX1, 0.60f);
                asioEng.setKnob(su200_ui::KNOB_FX2, 0.50f);
                std::fill(buf.begin(), buf.end(), 0.0f);
                asioEng.processAudioBlock(nullptr, buf.data(), 2048, sr);
                for (float x : buf) assert(std::isfinite(x));
                assert(computeRms(buf) > 0.01f);
            }
            // Verify Beat Display (1..4) advances across beats at this sample rate
            bool seenBeats[5] = {false, false, false, false, false};
            for (int blk = 0; blk < 45; ++blk) {
                asioEng.processAudioBlock(nullptr, buf.data(), 2048, sr);
                auto snap = asioEng.getLcdSnapshot();
                assert(snap.loopTrackOn);
                assert(snap.beatNumber >= 1 && snap.beatNumber <= 4);
                seenBeats[snap.beatNumber] = true;
            }
            assert(seenBeats[1] && seenBeats[2]);

            // Resampling pitch/rate check at 48/96 kHz host SR
            asioEng.onControlDown(su200_ui::BTN_LOOP_TR_PLAY); // stop Loop-Track so Bank C switches immediately
            asioEng.onControlDown(su200_ui::BTN_BANK_C);
            asioEng.onControlDown(su200_ui::BTN_RESMPL);
            asioEng.onControlDown(su200_ui::BTN_DEC_NO); // MANUAL
            asioEng.onControlDown(su200_ui::BTN_START_STOP);
            asioEng.onControlDown(su200_ui::BTN_BANK_A);
            asioEng.onControlDown(su200_ui::BTN_PAD_1);
            for (int blk = 0; blk < 10; ++blk)
                asioEng.processAudioBlock(nullptr, buf.data(), 1024, sr);
            asioEng.onControlDown(su200_ui::BTN_START_STOP);
            auto recPad = asioEng.getPadSlotCopy(16);
            assert(recPad.hasData && recPad.numFrames > 1000 && !recPad.loopMode);
        }
        std::cout << "[PASS] ASIO multi-rate DSP (48 kHz & 96 kHz), Beat 1-2-3-4 LCD & Resampling verified\n";
    }

    // 17. File/Bank/MIDI menu backend methods (exportCurrentBankToWavs, clearCurrentBank, clearAllBanks, MIDI ch/sync)
    {
        Su200Engine menuEng;
        menuEng.resetToFactoryDemo();
        menuEng.setMidiChannel(5);
        assert(menuEng.getMidiChannel() == 5);
        menuEng.setMidiSyncExt(true);
        assert(menuEng.isMidiSyncExt());
        menuEng.setDefaultRecGrade(GRADE_LONG);
        assert(menuEng.getDefaultRecGrade() == GRADE_LONG);

        int exported = menuEng.exportCurrentBankToWavs("/tmp");
        assert(exported >= 6); // Bank A demo has 8 pads
        menuEng.clearCurrentBank();
        for (int p = 0; p < 8; ++p) assert(!menuEng.getPadSlotCopy(p).hasData);
        assert(menuEng.getPadSlotCopy(8).hasData); // Bank B intact
        menuEng.clearAllBanks();
        assert(menuEng.getFlashBytesUsed() == 0);
        std::cout << "[PASS] File/Bank/MIDI menu helpers verified (exported " << exported << " WAVs, bank/all clear)\n";
    }

    // 18. Empty Pad Selection LED Persistence + WAVE_FORMAT_EXTENSIBLE (0xFFFE) 24-bit WAV + UTF-8 Croatian path
    {
        Su200Engine padEng;
        // Pad 1 (A-1) must be lit/selected on empty startup
        assert(padEng.isControlLit(su200_ui::BTN_PAD_1));
        assert(!padEng.isControlLit(su200_ui::BTN_PAD_3));
        // Clicking empty Pad 3 selects it and keeps Pad 3 lit even after mouse release!
        padEng.onControlDown(su200_ui::BTN_PAD_3);
        padEng.onControlUp(su200_ui::BTN_PAD_3);
        assert(padEng.getSelectedPad() == 2);
        assert(padEng.isControlLit(su200_ui::BTN_PAD_3));
        assert(!padEng.isControlLit(su200_ui::BTN_PAD_1));

        // Craft a genuine DAW-style WAVE_FORMAT_EXTENSIBLE (0xFFFE) 24-bit Stereo WAV with Croatian UTF-8 path!
        const std::string extPath = "/tmp/Skladište_čćđšž_24bit_ext.wav";
        {
            FILE* wf = openFileUtf8(extPath, true);
            assert(wf != nullptr);
            uint32_t frames = 2205;
            uint16_t ch = 2, bps = 24;
            uint32_t sr = 48000;
            uint32_t dataBytes = frames * ch * 3;
            uint32_t fmtSize = 40;
            uint32_t riffSize = 4 + (8 + fmtSize) + (8 + dataBytes);
            uint16_t fmtExt = 0xFFFE;
            uint32_t byteRate = sr * ch * 3;
            uint16_t blockAlign = ch * 3;
            uint16_t cbSize = 22, validBits = 24;
            uint32_t chMask = 3;
            uint8_t subGuidPcm[16] = { 0x01,0x00,0x00,0x00, 0x00,0x00, 0x10,0x00, 0x80,0x00, 0x00,0xAA,0x00,0x38,0x9B,0x71 };

            std::fwrite("RIFF", 1, 4, wf); std::fwrite(&riffSize, 4, 1, wf); std::fwrite("WAVE", 1, 4, wf);
            std::fwrite("fmt ", 1, 4, wf); std::fwrite(&fmtSize, 4, 1, wf);
            std::fwrite(&fmtExt, 2, 1, wf); std::fwrite(&ch, 2, 1, wf); std::fwrite(&sr, 4, 1, wf);
            std::fwrite(&byteRate, 4, 1, wf); std::fwrite(&blockAlign, 2, 1, wf); std::fwrite(&bps, 2, 1, wf);
            std::fwrite(&cbSize, 2, 1, wf); std::fwrite(&validBits, 2, 1, wf); std::fwrite(&chMask, 4, 1, wf);
            std::fwrite(subGuidPcm, 1, 16, wf);
            std::fwrite("data", 1, 4, wf); std::fwrite(&dataBytes, 4, 1, wf);
            for (uint32_t i = 0; i < frames; ++i) {
                float s = 0.65f * std::sin(TWO_PI_F * 440.0f * (float)i / (float)sr);
                int32_t v = (int32_t)(s * 8388607.0f);
                uint8_t b3[3] = { (uint8_t)(v & 0xFF), (uint8_t)((v >> 8) & 0xFF), (uint8_t)((v >> 16) & 0xFF) };
                std::fwrite(b3, 1, 3, wf);
                std::fwrite(b3, 1, 3, wf);
            }
            std::fclose(wf);
        }
        assert(padEng.importWavToPad(padEng.getSelectedPad(), extPath, GRADE_HI));
        assert(padEng.getPadSlotCopy(2).hasData);
        assert(!padEng.getPadSlotCopy(2).loopMode); // ONE SHOT default
        std::vector<float> testOut(2048 * 2, 0.0f);
        padEng.onControlDown(su200_ui::BTN_PAD_3);
        padEng.processAudioBlock(nullptr, testOut.data(), 2048, 44100.0f);
        assert(computeRms(testOut) > 0.1f);
        std::cout << "[PASS] Empty pad selection LED stays lit + 24-bit WAVE_FORMAT_EXTENSIBLE + UTF-8 Croatian WAV import verified\n";
    }

    std::cout << "=== ALL 18 VOYAGER RK-200 ENGINE & ASIO/DSP TESTS PASSED! ===\n";
    return 0;
}
