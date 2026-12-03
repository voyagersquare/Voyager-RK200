// Voyager-RK200 — Standalone Windows 11 Yamaha SU200 Sampling Unit Emulator
// Native Win32 + GDI+ + WASAPI + WinMM MIDI + Embedded Blender 4.0 Cycles 3D UI

#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <gdiplus.h>

#include <memory>
#include <string>
#include <vector>
#include <cmath>
#include <algorithm>
#include <array>

#include "layout_coords.h"
#include "resource_ids.h"
#include "su200_engine.h"
#include "su200_lcd.h"
#include "win_audio.h"
#include "win_midi.h"

using namespace su200;
using namespace su200_ui;

namespace {

constexpr float ASPECT_RATIO = (float)UI_RENDER_W / (float)UI_RENDER_H; // 257 / 210
constexpr UINT_PTR TIMER_UI_REFRESH = 1;

// Menu command IDs
constexpr UINT CMD_LOAD_WAV      = 4001;
constexpr UINT CMD_SAVE_WAV      = 4002;
constexpr UINT CMD_SAVE_FLASH    = 4003;
constexpr UINT CMD_LOAD_FLASH    = 4004;
constexpr UINT CMD_RESET_FACTORY = 4005;
constexpr UINT CMD_TOGGLE_MIC    = 4006;
constexpr UINT CMD_ABOUT         = 4007;
constexpr UINT CMD_MIDI_NONE     = 4100;
constexpr UINT CMD_MIDI_BASE     = 4101; // + device index

struct AppState {
    HWND hwnd = nullptr;
    ULONG_PTR gdiplusToken = 0;

    std::unique_ptr<Gdiplus::Bitmap> imgBase;
    std::unique_ptr<Gdiplus::Bitmap> imgLit;
    std::unique_ptr<Gdiplus::Bitmap> imgPressed;
    std::unique_ptr<Gdiplus::Bitmap> imgKnobStrip;

    // Backbuffer for tear-free 60 FPS rendering
    std::unique_ptr<Gdiplus::Bitmap> backBuf;
    int backW = 0, backH = 0;

    Su200Engine engine;
    WasapiAudioEngine audio;
    WinMidiInput midi;

    // Interactive pointer tracking
    int   pressedCtrl   = -1;
    int   draggingKnob  = -1;
    int   dragStartY    = 0;
    float dragStartVal  = 0.0f;
    bool  draggingRib   = false;
    bool  micSelected   = false;

    // Keyboard held states (for visual depression)
    std::array<bool, BTN_COUNT> keyPressed{};

    std::string flashFilePath;
};

AppState* gApp = nullptr;

// Helper: UTF-16 <-> UTF-8
std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int sz = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(sz, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), sz, nullptr, nullptr);
    return s;
}

std::wstring getExeDirectory() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf);
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : path.substr(0, pos);
}

// Load PNG directly from embedded Win32 RCDATA resource (falls back to assets/ on disk!)
std::unique_ptr<Gdiplus::Bitmap> loadPngResourceOrFile(UINT resId, const wchar_t* relFile) {
    // 1. Check for external override in assets/ next to .exe (allows user modding!)
    std::wstring diskPath = getExeDirectory() + L"\\" + relFile;
    if (GetFileAttributesW(diskPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        auto bmp = std::make_unique<Gdiplus::Bitmap>(diskPath.c_str());
        if (bmp && bmp->GetLastStatus() == Gdiplus::Ok) return bmp;
    }

    // 2. Load from embedded RCDATA resource inside the standalone .exe!
    HMODULE hMod = GetModuleHandleW(nullptr);
    HRSRC hRes = FindResourceW(hMod, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!hRes) return nullptr;
    DWORD sz = SizeofResource(hMod, hRes);
    HGLOBAL hMem = LoadResource(hMod, hRes);
    if (!hMem || sz == 0) return nullptr;
    void* pData = LockResource(hMem);
    if (!pData) return nullptr;

    HGLOBAL hBuf = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (!hBuf) return nullptr;
    void* pCopy = GlobalLock(hBuf);
    std::memcpy(pCopy, pData, sz);
    GlobalUnlock(hBuf);

    IStream* pStream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(hBuf, TRUE, &pStream))) {
        GlobalFree(hBuf);
        return nullptr;
    }

    auto bmp = std::make_unique<Gdiplus::Bitmap>(pStream);
    pStream->Release();
    if (bmp && bmp->GetLastStatus() == Gdiplus::Ok) return bmp;
    return nullptr;
}

// Hit testing helpers (client px -> normalized 0..1)
bool hitRect(float u, float v, const NormRect& r, float pad = 0.0f) {
    return u >= (r.u0 - pad) && u <= (r.u1 + pad) && v >= (r.v0 - pad) && v <= (r.v1 + pad);
}

int hitControl(float u, float v) {
    for (int i = 0; i < BTN_COUNT; ++i) {
        if (hitRect(u, v, CONTROL_RECTS[i], 0.002f)) return i;
    }
    return -1;
}

int hitKnob(float u, float v) {
    for (int i = 0; i < KNOB_COUNT; ++i) {
        float du = u - KNOB_SPECS[i].cu;
        float dv = (v - KNOB_SPECS[i].cv) / ASPECT_RATIO;
        float dist = std::sqrt(du * du + dv * dv);
        if (dist <= KNOB_SPECS[i].radius_u * 1.18f) return i;
    }
    return -1;
}

int hitIoHotspot(float u, float v) {
    for (int i = 0; i < IO_COUNT; ++i) {
        if (hitRect(u, v, IO_HOTSPOT_RECTS[i])) return i;
    }
    return -1;
}

// Native Windows File Dialogs for SmartMedia Card WAV & Flash Bank I/O
void openLoadWavDialog(HWND hwnd, int targetPad) {
    wchar_t fileBuf[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"WAV Audio Files (*.wav)\0*.wav\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Yamaha SU200 — Load WAV to Pad";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        gApp->engine.importWavToPad(targetPad, wideToUtf8(fileBuf), GRADE_STD);
    }
}

void openSaveWavDialog(HWND hwnd, int sourcePad) {
    wchar_t fileBuf[MAX_PATH] = L"SU200_PAD.wav";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"WAV Audio Files (*.wav)\0*.wav\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"wav";
    ofn.lpstrTitle = L"Yamaha SU200 — Export Pad to WAV";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (GetSaveFileNameW(&ofn)) {
        gApp->engine.exportPadToWav(sourcePad, wideToUtf8(fileBuf));
    }
}

void openSaveFlashDialog(HWND hwnd) {
    wchar_t fileBuf[MAX_PATH] = L"SU200_BANK.su2f";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"SU200 SmartMedia Bank (*.su2f)\0*.su2f\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"su2f";
    ofn.lpstrTitle = L"Save 896 KB SmartMedia Bank";
    ofn.Flags = OFN_OVERWRITEPROMPT;
    if (GetSaveFileNameW(&ofn)) {
        gApp->engine.saveFlashMemory(wideToUtf8(fileBuf));
    }
}

void openLoadFlashDialog(HWND hwnd) {
    wchar_t fileBuf[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"SU200 SmartMedia Bank (*.su2f)\0*.su2f\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Load 896 KB SmartMedia Bank";
    ofn.Flags = OFN_FILEMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        gApp->engine.loadFlashMemory(wideToUtf8(fileBuf));
    }
}

void showContextMenu(HWND hwnd, int screenX, int screenY) {
    HMENU hMenu = CreatePopupMenu();
    AppendMenuW(hMenu, MF_STRING, CMD_LOAD_WAV, L"SmartMedia Card: Load WAV to Selected Pad...");
    AppendMenuW(hMenu, MF_STRING, CMD_SAVE_WAV, L"SmartMedia Card: Export Selected Pad as WAV...");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, CMD_LOAD_FLASH, L"Load Full 896 KB Bank (.su2f)...");
    AppendMenuW(hMenu, MF_STRING, CMD_SAVE_FLASH, L"Save Full 896 KB Bank (.su2f)...");
    AppendMenuW(hMenu, MF_STRING, CMD_RESET_FACTORY, L"Restore Factory Demo Bank");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);

    // MIDI In submenu
    HMENU hMidi = CreatePopupMenu();
    auto devs = WinMidiInput::listDevices();
    AppendMenuW(hMidi, MF_STRING | (gApp->midi.activeDevice() < 0 ? MF_CHECKED : 0), CMD_MIDI_NONE, L"(None / Disconnected)");
    for (size_t i = 0; i < devs.size(); ++i) {
        UINT flags = MF_STRING | (gApp->midi.activeDevice() == (int)i ? MF_CHECKED : 0);
        AppendMenuW(hMidi, flags, CMD_MIDI_BASE + (UINT)i, devs[i].c_str());
    }
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hMidi, L"MIDI IN Device");

    AppendMenuW(hMenu, MF_STRING | (gApp->micSelected ? MF_CHECKED : 0), CMD_TOGGLE_MIC,
                L"Input Source: MIC Priority (checked = MIC, unchecked = LINE)");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, CMD_ABOUT, L"Keyboard Shortcuts & SU200 Info...");

    UINT cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                              screenX, screenY, 0, hwnd, nullptr);
    DestroyMenu(hMenu);

    if (cmd == CMD_LOAD_WAV) {
        openLoadWavDialog(hwnd, gApp->engine.getSelectedPad());
    } else if (cmd == CMD_SAVE_WAV) {
        openSaveWavDialog(hwnd, gApp->engine.getSelectedPad());
    } else if (cmd == CMD_SAVE_FLASH) {
        openSaveFlashDialog(hwnd);
    } else if (cmd == CMD_LOAD_FLASH) {
        openLoadFlashDialog(hwnd);
    } else if (cmd == CMD_RESET_FACTORY) {
        gApp->engine.resetToFactoryDemo();
    } else if (cmd == CMD_TOGGLE_MIC) {
        gApp->micSelected = !gApp->micSelected;
        gApp->engine.setMicInputActive(gApp->micSelected);
    } else if (cmd == CMD_MIDI_NONE) {
        gApp->midi.close();
    } else if (cmd >= CMD_MIDI_BASE && cmd < CMD_MIDI_BASE + 64) {
        UINT devIdx = cmd - CMD_MIDI_BASE;
        gApp->midi.open(devIdx, [](uint8_t st, uint8_t d1, uint8_t d2) {
            if (gApp) gApp->engine.handleMidiMessage(st, d1, d2);
        });
    } else if (cmd == CMD_ABOUT) {
        MessageBoxW(
            hwnd,
            L"Yamaha SU200 Sampling Unit Emulator (Voyager-RK200)\n"
            L"Blender 4.0 3D UI + Native Windows 11 WASAPI & WinMM MIDI\n\n"
            L"Keyboard Shortcuts:\n"
            L"  1 - 8 : Pads 1..8 (drag & drop .wav directly onto pads!)\n"
            L"  9 / I : Audio In Toggle\n"
            L"  A / B / C : Bank A / B / C\n"
            L"  L : Loop-Track Play (Auto BPM Sync)\n"
            L"  Space : Start / Stop\n"
            L"  R : Record   |   M : Resample   |   T : Tap Tempo\n"
            L"  Q W E / Z X V : 6 DSP Effects (Loop Remix, Slice, Tech Mod, Dist/Lo-Fi, Delay, Filter)\n"
            L"  S : Scratch (use vertical Ribbon Controller!)   |   J : Job   |   Esc : Exit\n"
            L"  - / + : BPM / -1 NO / +1 YES\n\n"
            L"Tip: Right-click anywhere or click 3.3V CARD / MIDI IN along the top edge!",
            L"Yamaha SU200 — Voyager-RK200",
            MB_OK | MB_ICONINFORMATION
        );
    }
}

// Map PC keyboard VK code to SU200 ControlId
int mapKeyToControl(WPARAM vk) {
    if (vk >= '1' && vk <= '8') return BTN_PAD_1 + (int)(vk - '1');
    switch (vk) {
        case '9': case 'I': return BTN_AUDIO_IN;
        case 'A': return BTN_BANK_A;
        case 'B': return BTN_BANK_B;
        case 'C': return BTN_BANK_C;
        case 'L': return BTN_LOOP_TR_PLAY;
        case VK_SPACE: return BTN_START_STOP;
        case 'R': return BTN_REC;
        case 'M': return BTN_RESMPL;
        case 'T': return BTN_TAP;
        case 'H': case VK_SHIFT: return BTN_HOLD;
        case 'S': return BTN_SCRATCH;
        case 'J': return BTN_JOB;
        case VK_ESCAPE: return BTN_EXIT;
        case VK_OEM_MINUS: case VK_SUBTRACT: return BTN_DEC_NO;
        case VK_OEM_PLUS:  case VK_ADD:      return BTN_INC_YES;
        case 'Q': return BTN_FX_LOOP_REMIX;
        case 'W': return BTN_FX_SLICE;
        case 'E': return BTN_FX_TECH_MOD;
        case 'Z': return BTN_FX_DIST_LOFI;
        case 'X': return BTN_FX_DELAY;
        case 'V': return BTN_FX_FILTER;
        default:  return -1;
    }
}

// Render the complete photorealistic Blender 3D interface + live LCD + 3D knobs + LED overlays!
void renderFrame(HWND hwnd, HDC hdc) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int cw = std::max(1, (int)(rc.right - rc.left));
    int ch = std::max(1, (int)(rc.bottom - rc.top));

    if (!gApp->backBuf || gApp->backW != cw || gApp->backH != ch) {
        gApp->backBuf = std::make_unique<Gdiplus::Bitmap>(cw, ch, PixelFormat32bppPARGB);
        gApp->backW = cw;
        gApp->backH = ch;
    }

    Gdiplus::Graphics g(gApp->backBuf.get());
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);

    const float fw = (float)cw;
    const float fh = (float)ch;

    // 1. Base Blender 3D unlit chassis render
    if (gApp->imgBase) {
        g.DrawImage(gApp->imgBase.get(), Gdiplus::RectF(0, 0, fw, fh));
    } else {
        Gdiplus::SolidBrush fallback(Gdiplus::Color(255, 210, 215, 220));
        g.FillRectangle(&fallback, 0, 0, cw, ch);
    }

    // 2. Blender 3D Illuminated LED & Physically Pressed Button/Pad Overlays
    if (gApp->imgLit && gApp->imgPressed) {
        const float srcW = (float)gApp->imgLit->GetWidth();
        const float srcH = (float)gApp->imgLit->GetHeight();
        for (int i = 0; i < BTN_COUNT; ++i) {
            bool pressed = (gApp->pressedCtrl == i) || gApp->keyPressed[i];
            bool lit = gApp->engine.isControlLit(i);
            if (!pressed && !lit) continue;

            // Include small 0.45% margin around cap so Blender Cycles bezel light-spill blends seamlessly!
            const NormRect& nr = CONTROL_RECTS[i];
            float padU = 0.0045f;
            float padV = 0.0045f * ASPECT_RATIO;
            float u0 = std::max(0.0f, nr.u0 - padU);
            float v0 = std::max(0.0f, nr.v0 - padV);
            float u1 = std::min(1.0f, nr.u1 + padU);
            float v1 = std::min(1.0f, nr.v1 + padV);

            Gdiplus::Bitmap* srcBmp = pressed ? gApp->imgPressed.get() : gApp->imgLit.get();
            Gdiplus::RectF dstR(u0 * fw, v0 * fh, (u1 - u0) * fw, (v1 - v0) * fh);
            g.DrawImage(srcBmp, dstR, u0 * srcW, v0 * srcH, (u1 - u0) * srcW, (v1 - v0) * srcH, Gdiplus::UnitPixel);
        }
    }

    // 3. Blender 3D 64-Frame Rotating Fluted Knobs (VOLUME, EFFECT CONTROL 1, EFFECT CONTROL 2)
    if (gApp->imgKnobStrip) {
        for (int k = 0; k < KNOB_COUNT; ++k) {
            float val = gApp->engine.getKnob(k);
            int frame = std::clamp((int)std::round(val * (KNOB_FRAMES - 1)), 0, KNOB_FRAMES - 1);
            // Match Blender Knob_Cam ortho_scale = 23.0mm on 257mm chassis => 23/257 = 0.0895 width!
            float diamPx = (23.0f / 257.0f) * fw;
            float cxPx = KNOB_SPECS[k].cu * fw;
            float cyPx = KNOB_SPECS[k].cv * fh;
            Gdiplus::RectF dstK(cxPx - diamPx * 0.5f, cyPx - diamPx * 0.5f, diamPx, diamPx);
            g.DrawImage(
                gApp->imgKnobStrip.get(), dstK,
                (float)(frame * KNOB_FRAME_SIZE), 0.0f,
                (float)KNOB_FRAME_SIZE, (float)KNOB_FRAME_SIZE,
                Gdiplus::UnitPixel
            );
        }
    }

    // 4. Live Backlit Green Yamaha SU200 LCD Display
    {
        Gdiplus::RectF lcdR(
            LCD_SCREEN_RECT.u0 * fw,
            LCD_SCREEN_RECT.v0 * fh,
            (LCD_SCREEN_RECT.u1 - LCD_SCREEN_RECT.u0) * fw,
            (LCD_SCREEN_RECT.v1 - LCD_SCREEN_RECT.v0) * fh
        );
        LcdSnapshot snap = gApp->engine.getLcdSnapshot();
        drawSu200Lcd(g, lcdR, snap);
    }

    // 5. Ribbon Controller tactile touch indicator glow when dragging
    if (gApp->engine.isRibbonTouching()) {
        float ry = (RIBBON_RECT.v1 - gApp->engine.getRibbonPos() * (RIBBON_RECT.v1 - RIBBON_RECT.v0)) * fh;
        float rx0 = (RIBBON_RECT.u0 + 0.008f) * fw;
        float rw  = (RIBBON_RECT.u1 - RIBBON_RECT.u0 - 0.016f) * fw;
        Gdiplus::SolidBrush glow(Gdiplus::Color(150, 255, 160, 75));
        g.FillRectangle(&glow, rx0, ry - 4.0f, rw, 8.0f);
    }

    // Present backbuffer to window DC
    Gdiplus::Graphics screenG(hdc);
    screenG.DrawImage(gApp->backBuf.get(), 0, 0);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            DragAcceptFiles(hwnd, TRUE);
            SetTimer(hwnd, TIMER_UI_REFRESH, 16, nullptr); // ~60 FPS UI/LCD refresh
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_UI_REFRESH) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_ERASEBKGND:
            return 1; // Double-buffered

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            renderFrame(hwnd, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        // Lock window resizing to exact 257:210 Yamaha SU200 hardware aspect ratio!
        case WM_SIZING: {
            RECT* r = reinterpret_cast<RECT*>(lParam);
            RECT adj = { 0, 0, 0, 0 };
            AdjustWindowRect(&adj, (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE), FALSE);
            int nonClientW = adj.right - adj.left;
            int nonClientH = adj.bottom - adj.top;
            int cw = std::max(480, (int)(r->right - r->left) - nonClientW);
            int ch = std::max(392, (int)(r->bottom - r->top) - nonClientH);

            if (wParam == WMSZ_TOP || wParam == WMSZ_BOTTOM) {
                cw = (int)std::round(ch * ASPECT_RATIO);
                r->right = r->left + cw + nonClientW;
            } else {
                ch = (int)std::round(cw / ASPECT_RATIO);
                if (wParam == WMSZ_TOPLEFT || wParam == WMSZ_TOPRIGHT)
                    r->top = r->bottom - (ch + nonClientH);
                else
                    r->bottom = r->top + ch + nonClientH;
            }
            return TRUE;
        }

        case WM_LBUTTONDOWN: {
            SetCapture(hwnd);
            RECT rc; GetClientRect(hwnd, &rc);
            float u = (float)GET_X_LPARAM(lParam) / std::max(1L, rc.right - rc.left);
            float v = (float)GET_Y_LPARAM(lParam) / std::max(1L, rc.bottom - rc.top);

            // 1. Check Knobs
            int k = hitKnob(u, v);
            if (k >= 0) {
                gApp->draggingKnob = k;
                gApp->dragStartY = GET_Y_LPARAM(lParam);
                gApp->dragStartVal = gApp->engine.getKnob(k);
                return 0;
            }
            // 2. Check Ribbon Controller (bottom = 0.0, top = 1.0)
            if (hitRect(u, v, RIBBON_RECT, 0.004f)) {
                gApp->draggingRib = true;
                float pos01 = 1.0f - (v - RIBBON_RECT.v0) / (RIBBON_RECT.v1 - RIBBON_RECT.v0);
                gApp->engine.onRibbonDown(pos01);
                return 0;
            }
            // 3. Check all 37 Buttons & Pads
            int c = hitControl(u, v);
            if (c >= 0) {
                gApp->pressedCtrl = c;
                gApp->engine.onControlDown(c);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            // 4. Check Top-Edge Rear I/O Hotspots
            int io = hitIoHotspot(u, v);
            if (io >= 0) {
                ReleaseCapture();
                POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                ClientToScreen(hwnd, &pt);
                if (io == IO_CARD) {
                    openLoadWavDialog(hwnd, gApp->engine.getSelectedPad());
                } else if (io == IO_POWER) {
                    PostMessageW(hwnd, WM_CLOSE, 0, 0);
                } else {
                    showContextMenu(hwnd, pt.x, pt.y);
                }
                return 0;
            }
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            RECT rc; GetClientRect(hwnd, &rc);
            float u = (float)GET_X_LPARAM(lParam) / std::max(1L, rc.right - rc.left);
            float v = (float)GET_Y_LPARAM(lParam) / std::max(1L, rc.bottom - rc.top);
            int k = hitKnob(u, v);
            if (k >= 0) {
                gApp->engine.setKnob(k, (k == KNOB_VOLUME) ? 0.80f : 0.50f);
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            RECT rc; GetClientRect(hwnd, &rc);
            int y = GET_Y_LPARAM(lParam);
            if (gApp->draggingKnob >= 0) {
                float delta = (float)(gApp->dragStartY - y) / 160.0f;
                gApp->engine.setKnob(gApp->draggingKnob, gApp->dragStartVal + delta);
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (gApp->draggingRib) {
                float v = (float)y / std::max(1L, rc.bottom - rc.top);
                float pos01 = 1.0f - (v - RIBBON_RECT.v0) / (RIBBON_RECT.v1 - RIBBON_RECT.v0);
                gApp->engine.onRibbonMove(pos01);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (GetCapture() == hwnd) ReleaseCapture();
            if (gApp->draggingKnob >= 0) {
                gApp->draggingKnob = -1;
            }
            if (gApp->draggingRib) {
                gApp->draggingRib = false;
                gApp->engine.onRibbonUp();
            }
            if (gApp->pressedCtrl >= 0) {
                gApp->engine.onControlUp(gApp->pressedCtrl);
                gApp->pressedCtrl = -1;
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(hwnd, &pt);
            RECT rc; GetClientRect(hwnd, &rc);
            float u = (float)pt.x / std::max(1L, rc.right - rc.left);
            float v = (float)pt.y / std::max(1L, rc.bottom - rc.top);
            int k = hitKnob(u, v);
            if (k >= 0) {
                int notches = GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
                gApp->engine.setKnob(k, gApp->engine.getKnob(k) + notches * 0.04f);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_RBUTTONUP: {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ClientToScreen(hwnd, &pt);
            showContextMenu(hwnd, pt.x, pt.y);
            return 0;
        }

        // Drag & Drop WAV files directly onto Pads 1..8!
        case WM_DROPFILES: {
            HDROP hDrop = (HDROP)wParam;
            POINT pt = {};
            DragQueryPoint(hDrop, &pt);
            RECT rc; GetClientRect(hwnd, &rc);
            float u = (float)pt.x / std::max(1L, rc.right - rc.left);
            float v = (float)pt.y / std::max(1L, rc.bottom - rc.top);

            int targetPad = gApp->engine.getSelectedPad();
            int hit = hitControl(u, v);
            if (hit >= BTN_PAD_1 && hit <= BTN_PAD_8) {
                targetPad = gApp->engine.getCurrentBank() * PADS_PER_BANK + (hit - BTN_PAD_1);
            }

            UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < count; ++i) {
                wchar_t path[MAX_PATH] = {};
                if (DragQueryFileW(hDrop, i, path, MAX_PATH)) {
                    int p = std::min(TOTAL_PADS - 1, targetPad + (int)i);
                    gApp->engine.importWavToPad(p, wideToUtf8(path), GRADE_STD);
                }
            }
            DragFinish(hDrop);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_KEYDOWN: {
            if (lParam & (1 << 30)) return 0; // ignore auto-repeat
            int c = mapKeyToControl(wParam);
            if (c >= 0) {
                gApp->keyPressed[c] = true;
                gApp->engine.onControlDown(c);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_KEYUP: {
            int c = mapKeyToControl(wParam);
            if (c >= 0) {
                gApp->keyPressed[c] = false;
                gApp->engine.onControlUp(c);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_APP + 1:
            openSaveWavDialog(hwnd, (int)wParam);
            return 0;

        case WM_APP + 2:
            openLoadWavDialog(hwnd, (int)wParam);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_UI_REFRESH);
            if (gApp) {
                // Persist non-volatile 896 KB Flash memory automatically on power-off!
                gApp->engine.saveFlashMemory(gApp->flashFilePath);
                gApp->midi.close();
                gApp->audio.stop();
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
    // Enable crisp Per-Monitor-V2 DPI scaling on Windows 11
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
        auto fn = reinterpret_cast<SetDpiCtxFn>(reinterpret_cast<void*>(GetProcAddress(hUser32, "SetProcessDpiAwarenessContext")));
        if (fn) fn((HANDLE)-4); // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    }

    AppState app;
    gApp = &app;

    Gdiplus::GdiplusStartupInput gdiIn;
    Gdiplus::GdiplusStartup(&app.gdiplusToken, &gdiIn, nullptr);

    // Load Blender 4.0 Cycles rendered 3D UI layers from embedded .exe resources
    app.imgBase      = loadPngResourceOrFile(IDR_PNG_UI_BASE,    L"assets\\ui_base.png");
    app.imgLit       = loadPngResourceOrFile(IDR_PNG_UI_LIT,     L"assets\\ui_lit.png");
    app.imgPressed   = loadPngResourceOrFile(IDR_PNG_UI_PRESSED, L"assets\\ui_pressed.png");
    app.imgKnobStrip = loadPngResourceOrFile(IDR_PNG_KNOB_STRIP, L"assets\\knob_strip.png");

    // Load saved non-volatile 896 KB Flash memory if present next to .exe
    app.flashFilePath = wideToUtf8(getExeDirectory() + L"\\su200_flash.bin");
    app.engine.loadFlashMemory(app.flashFilePath);

    // Connect JOB -> SAVE / LOAD buttons asynchronously to native Windows file dialogs
    app.engine.onRequestSaveDialog = [&](int padIdx) {
        PostMessageW(app.hwnd, WM_APP + 1, (WPARAM)padIdx, 0);
    };
    app.engine.onRequestLoadDialog = [&](int padIdx) {
        PostMessageW(app.hwnd, WM_APP + 2, (WPARAM)padIdx, 0);
    };

    // Auto-open first MIDI In device if one is connected
    if (midiInGetNumDevs() > 0) {
        app.midi.open(0, [&](uint8_t st, uint8_t d1, uint8_t d2) {
            app.engine.handleMidiMessage(st, d1, d2);
        });
    }

    // Start low-latency Windows 11 WASAPI audio output & mic/line-in capture
    app.audio.start([&](const float* inStereo, float* outStereo, int frames, float sr) {
        app.engine.processAudioBlock(inStereo, outStereo, frames, sr);
    });

    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hIcon         = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm       = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"YamahaSU200_VoyagerRK200";
    RegisterClassExW(&wc);

    // Initial comfortable desktop window size (1080 x 882 -> exact 257:210 ratio!)
    int initW = 1080;
    int initH = (int)std::round(initW / ASPECT_RATIO);
    RECT wr = { 0, 0, initW, initH };
    DWORD style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&wr, style, FALSE);

    app.hwnd = CreateWindowExW(
        0, wc.lpszClassName,
        L"YAMAHA SU200 — Sampling Unit Emulator (Voyager-RK200)",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        nullptr, nullptr, hInst, nullptr
    );

    ShowWindow(app.hwnd, nCmdShow);
    UpdateWindow(app.hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // Release GDI+ bitmaps BEFORE GdiplusShutdown!
    app.backBuf.reset();
    app.imgBase.reset();
    app.imgLit.reset();
    app.imgPressed.reset();
    app.imgKnobStrip.reset();
    Gdiplus::GdiplusShutdown(app.gdiplusToken);
    gApp = nullptr;
    return 0;
}
