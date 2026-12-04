#pragma once
#ifdef _WIN32
#include <windows.h>
#include <gdiplus.h>
#include "su200_types.h"
#include <cstring>
#include <cctype>
#include <algorithm>

namespace su200 {

// Authentic 5x7 Hitachi HD44780 / Yamaha SU200 dot-matrix LCD glyph table
inline const uint8_t* getLcd5x7Glyph(char c) {
    // Each glyph is 7 rows of 5-bit masks (MSB = bit 4 = left pixel)
    static const uint8_t SPACE[7] = {0,0,0,0,0,0,0};
    static const uint8_t DIGITS[10][7] = {
        {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, // 0
        {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, // 1
        {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, // 2
        {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, // 3
        {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, // 4
        {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, // 5
        {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, // 6
        {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, // 7
        {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, // 8
        {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}  // 9
    };
    static const uint8_t UPPER[26][7] = {
        {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, // A
        {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, // B
        {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, // C
        {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, // D
        {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, // E
        {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, // F
        {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, // G
        {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, // H
        {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, // I
        {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, // J
        {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, // K
        {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, // L
        {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, // M
        {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, // N
        {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, // O
        {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, // P
        {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, // Q
        {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, // R
        {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, // S
        {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, // T
        {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, // U
        {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, // V
        {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, // W
        {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, // X
        {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, // Y
        {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}  // Z
    };
    static const uint8_t LOWER[26][7] = {
        {0x00,0x00,0x0E,0x01,0x0F,0x11,0x0F}, // a
        {0x10,0x10,0x16,0x19,0x11,0x11,0x1E}, // b
        {0x00,0x00,0x0E,0x10,0x10,0x11,0x0E}, // c
        {0x01,0x01,0x0D,0x13,0x11,0x11,0x0F}, // d
        {0x00,0x00,0x0E,0x11,0x1F,0x10,0x0E}, // e
        {0x06,0x09,0x08,0x1C,0x08,0x08,0x08}, // f
        {0x00,0x0F,0x11,0x11,0x0F,0x01,0x0E}, // g
        {0x10,0x10,0x16,0x19,0x11,0x11,0x11}, // h
        {0x04,0x00,0x0C,0x04,0x04,0x04,0x0E}, // i
        {0x02,0x00,0x06,0x02,0x02,0x12,0x0C}, // j
        {0x10,0x10,0x12,0x14,0x18,0x14,0x12}, // k
        {0x0C,0x04,0x04,0x04,0x04,0x04,0x0E}, // l
        {0x00,0x00,0x1A,0x15,0x15,0x11,0x11}, // m
        {0x00,0x00,0x16,0x19,0x11,0x11,0x11}, // n
        {0x00,0x00,0x0E,0x11,0x11,0x11,0x0E}, // o
        {0x00,0x00,0x1E,0x11,0x1E,0x10,0x10}, // p
        {0x00,0x00,0x0D,0x13,0x0F,0x01,0x01}, // q
        {0x00,0x00,0x16,0x19,0x10,0x10,0x10}, // r
        {0x00,0x00,0x0E,0x10,0x0E,0x01,0x1E}, // s
        {0x08,0x08,0x1C,0x08,0x08,0x09,0x06}, // t
        {0x00,0x00,0x11,0x11,0x11,0x13,0x0D}, // u
        {0x00,0x00,0x11,0x11,0x11,0x0A,0x04}, // v
        {0x00,0x00,0x11,0x11,0x15,0x15,0x0A}, // w
        {0x00,0x00,0x11,0x0A,0x04,0x0A,0x11}, // x
        {0x00,0x00,0x11,0x11,0x0F,0x01,0x0E}, // y
        {0x00,0x00,0x1F,0x02,0x04,0x08,0x1F}  // z
    };
    static const uint8_t DASH[7]  = {0x00,0x00,0x00,0x1F,0x00,0x00,0x00};
    static const uint8_t DOT[7]   = {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C};
    static const uint8_t QUEST[7] = {0x0E,0x11,0x01,0x02,0x04,0x00,0x04};
    static const uint8_t EXCL[7]  = {0x04,0x04,0x04,0x04,0x04,0x00,0x04};
    static const uint8_t SLASH[7] = {0x01,0x02,0x02,0x04,0x08,0x08,0x10};
    static const uint8_t PCT[7]   = {0x18,0x19,0x02,0x04,0x08,0x13,0x03};
    static const uint8_t PLUS[7]  = {0x00,0x04,0x04,0x1F,0x04,0x04,0x00};
    static const uint8_t GT[7]    = {0x10,0x08,0x04,0x02,0x04,0x08,0x10};

    if (c >= '0' && c <= '9') return DIGITS[c - '0'];
    if (c >= 'A' && c <= 'Z') return UPPER[c - 'A'];
    if (c >= 'a' && c <= 'z') return LOWER[c - 'a'];
    if (c == '-') return DASH;
    if (c == '.') return DOT;
    if (c == '?') return QUEST;
    if (c == '!') return EXCL;
    if (c == '/') return SLASH;
    if (c == '%') return PCT;
    if (c == '+') return PLUS;
    if (c == '>') return GT;
    return SPACE;
}

inline void drawSu200Lcd(Gdiplus::Graphics& g, const Gdiplus::RectF& r, const LcdSnapshot& lcd) {
    using namespace Gdiplus;

    // 1. Backlit green EL gradient (authentic Yamaha SU200 emerald-lime glow!)
    LinearGradientBrush bgBrush(
        PointF(r.X, r.Y), PointF(r.X, r.Y + r.Height),
        Color(255, 108, 198, 120),
        Color(255, 84, 174, 98)
    );
    g.FillRectangle(&bgBrush, r);

    // Subtle inner bezel cast shadow (top & left edge)
    SolidBrush topSh(Color(48, 8, 28, 12));
    g.FillRectangle(&topSh, r.X, r.Y, r.Width, r.Height * 0.045f);
    g.FillRectangle(&topSh, r.X, r.Y, r.Width * 0.025f, r.Height);

    Color inkCol(235, 18, 52, 26);
    Color ghostCol(34, 18, 52, 26);
    SolidBrush inkBrush(inkCol);
    SolidBrush ghostBrush(ghostCol);
    Pen gridPen(Color(190, 22, 60, 32), std::max(1.0f, r.Height * 0.011f));

    // 2. Top 3-Row Segmented Status Grid
    float y0 = r.Y + r.Height * 0.03f;
    float y1 = r.Y + r.Height * 0.20f;
    float y2 = r.Y + r.Height * 0.37f;
    float y3 = r.Y + r.Height * 0.54f;
    float padX = r.Width * 0.025f;

    g.DrawLine(&gridPen, r.X + padX, y1, r.X + r.Width - padX, y1);
    g.DrawLine(&gridPen, r.X + padX, y2, r.X + r.Width - padX, y2);
    g.DrawLine(&gridPen, r.X + padX, y3, r.X + r.Width - padX, y3);

    // Vertical cell dividers matching the exact photo!
    g.DrawLine(&gridPen, r.X + r.Width * 0.36f, y0, r.X + r.Width * 0.36f, y1);
    g.DrawLine(&gridPen, r.X + r.Width * 0.72f, y0, r.X + r.Width * 0.72f, y1);
    g.DrawLine(&gridPen, r.X + r.Width * 0.28f, y1, r.X + r.Width * 0.28f, y2);
    g.DrawLine(&gridPen, r.X + r.Width * 0.59f, y1, r.X + r.Width * 0.59f, y2);
    g.DrawLine(&gridPen, r.X + r.Width * 0.23f, y2, r.X + r.Width * 0.23f, y3);

    FontFamily ff(L"Arial");
    float smSize = std::max(6.5f, r.Height * 0.092f);
    Font smFont(&ff, smSize, FontStyleBold, UnitPixel);
    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentCenter);

    auto drawSeg = [&](const wchar_t* txt, float fx0, float fy0, float fw, float fh, bool active) {
        RectF box(r.X + r.Width * fx0, fy0, r.Width * fw, fh);
        g.DrawString(txt, -1, &smFont, box, &sf, active ? &inkBrush : &ghostBrush);
    };

    // Row 1: STEREO/MONO | HI/STD/LONG/EXLG | LINE/MIC
    drawSeg(lcd.stereo ? L"STEREO" : L"MONO", 0.04f, y0, 0.31f, y1 - y0, true);
    const wchar_t* grStr = (lcd.grade == GRADE_HI) ? L"HI" :
                           (lcd.grade == GRADE_STD) ? L"STD" :
                           (lcd.grade == GRADE_LONG) ? L"LONG" : L"EXLG";
    drawSeg(grStr, 0.37f, y0, 0.34f, y1 - y0, true);
    drawSeg(lcd.micInput ? L"MIC" : (lcd.midiSyncExt ? L"MIDI" : L"LINE"), 0.73f, y0, 0.24f, y1 - y0, true);

    // Row 2: TRG/GATE | LOOP/1SHOT | NORMAL -> / <- REV
    drawSeg(lcd.gateMode ? L"GATE" : L"TRG", 0.03f, y1, 0.24f, y2 - y1, true);
    drawSeg(lcd.loopMode ? L"LOOP" : L"1SHOT", 0.30f, y1, 0.28f, y2 - y1, true);
    drawSeg(lcd.reverseMode ? L"<- REV" : L"NORMAL ->", 0.60f, y1, 0.37f, y2 - y1, true);

    // Row 3: Beat display (1-2-3-4 during Loop-Track Play) OR REC/AUTO/MIDI status + Peak & Memory Bar
    if (lcd.loopTrackOn && !lcd.isRecording && !lcd.isResampling) {
        for (int b = 1; b <= 4; ++b) {
            wchar_t bStr[2] = { (wchar_t)(L'0' + b), 0 };
            drawSeg(bStr, 0.025f + (b - 1) * 0.048f, y2, 0.046f, y3 - y2, lcd.beatNumber == b);
        }
    } else {
        const wchar_t* r3Lbl = lcd.isResampling ? L"RESMPL" :
                               (lcd.isRecording ? L"REC" : (lcd.midiPulse ? L"MIDI" : (lcd.recAuto ? L"AUTO" : L"MANU")));
        drawSeg(r3Lbl, 0.02f, y2, 0.20f, y3 - y2, lcd.isRecording || lcd.isResampling || lcd.midiPulse);
    }

    // 14-segment peak meter (upper half of Row 3) + Flash Memory bar (lower thin bar)
    int segs = 14;
    float mx0 = r.X + r.Width * 0.26f;
    float mw  = r.Width * 0.70f;
    float segW = mw / segs;
    float myTop = y2 + (y3 - y2) * 0.16f;
    float myH   = (y3 - y2) * 0.44f;
    int litSegs = (int)(std::clamp(lcd.peakLevel * 1.4f, 0.0f, 1.0f) * segs + 0.5f);
    for (int i = 0; i < segs; ++i) {
        RectF sr(mx0 + i * segW + 1.0f, myTop, std::max(1.5f, segW - 2.2f), myH);
        g.FillRectangle(i < litSegs ? &inkBrush : &ghostBrush, sr);
    }
    // Thin 896KB Flash memory bar underneath level meter
    float memY = y2 + (y3 - y2) * 0.72f;
    float memH = std::max(1.5f, (y3 - y2) * 0.18f);
    g.FillRectangle(&ghostBrush, mx0, memY, mw, memH);
    g.FillRectangle(&inkBrush, mx0, memY, mw * std::clamp(lcd.memUsedFrac, 0.0f, 1.0f), memH);

    // 3. Main 2x8 5x7 Dot-Matrix Character Display (batched into 2 GDI+ calls for <0.1 ms render!)
    float areaX = r.X + r.Width * 0.05f;
    float areaY = y3 + r.Height * 0.045f;
    float areaW = r.Width * 0.90f;
    float areaH = (r.Y + r.Height - areaY) - r.Height * 0.04f;

    float cellW = areaW / 8.0f;
    float cellH = areaH / 2.0f;
    float dotStepX = (cellW * 0.84f) / 5.0f;
    float dotStepY = (cellH * 0.86f) / 7.0f;
    float dotW = std::max(1.2f, dotStepX * 0.78f);
    float dotH = std::max(1.2f, dotStepY * 0.78f);

    RectF onRects[560];
    RectF offRects[560];
    INT onCount = 0;
    INT offCount = 0;

    const char* lines[2] = { lcd.line1, lcd.line2 };
    for (int row = 0; row < 2; ++row) {
        size_t len = std::strlen(lines[row]);
        for (int col = 0; col < 8; ++col) {
            char ch = (col < (int)len) ? lines[row][col] : ' ';
            const uint8_t* glyph = getLcd5x7Glyph(ch);
            float cx = areaX + col * cellW + cellW * 0.08f;
            float cy = areaY + row * cellH + cellH * 0.07f;
            for (int py = 0; py < 7; ++py) {
                uint8_t bits = glyph[py];
                float ry = cy + py * dotStepY;
                for (int px = 0; px < 5; ++px) {
                    RectF dr(cx + px * dotStepX, ry, dotW, dotH);
                    if ((bits & (1 << (4 - px))) != 0) onRects[onCount++] = dr;
                    else offRects[offCount++] = dr;
                }
            }
        }
    }
    auto prevSmooth = g.GetSmoothingMode();
    g.SetSmoothingMode(SmoothingModeNone);
    if (offCount > 0) g.FillRectangles(&ghostBrush, offRects, offCount);
    if (onCount > 0)  g.FillRectangles(&inkBrush, onRects, onCount);
    g.SetSmoothingMode(prevSmooth);
}

} // namespace su200
#endif
