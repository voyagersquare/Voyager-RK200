// Voyager-RK200 — Standalone Windows 11 Yamaha SU200 Sampling Unit Emulator
// Native Win32 + GDI+ + ASIO 2.x + WASAPI + WinMM MIDI + Embedded Blender 4.0 Cycles 3D UI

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
#include <shlobj.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <gdiplus.h>

#include <memory>
#include <string>
#include <vector>
#include <cmath>
#include <algorithm>
#include <array>
#include <cstdio>

#include "layout_coords.h"
#include "resource_ids.h"
#include "su200_engine.h"
#include "su200_lcd.h"
#include "win_audio.h"
#include "win_asio.h"
#include "win_midi.h"

using namespace su200;
using namespace su200_ui;

namespace {

constexpr float ASPECT_RATIO = (float)UI_RENDER_W / (float)UI_RENDER_H; // 257 / 210
constexpr UINT_PTR TIMER_UI_REFRESH = 1;

constexpr UINT WM_APP_SAVE_WAV   = WM_APP + 1;
constexpr UINT WM_APP_LOAD_WAV   = WM_APP + 2;
constexpr UINT WM_APP_ASIO_RESET = WM_APP + 3;

// Menu command IDs
constexpr UINT CMD_FILE_NEW           = 4001;
constexpr UINT CMD_FILE_OPEN          = 4002;
constexpr UINT CMD_FILE_SAVE          = 4003;
constexpr UINT CMD_FILE_SAVE_AS       = 4004;
constexpr UINT CMD_FILE_IMPORT_WAV    = 4005;
constexpr UINT CMD_FILE_EXPORT_WAV    = 4006;
constexpr UINT CMD_FILE_EXPORT_BANK   = 4007;
constexpr UINT CMD_FILE_RESTORE_DEMO  = 4008;
constexpr UINT CMD_FILE_OPEN_FOLDER   = 4009;
constexpr UINT CMD_FILE_FLASH_INFO    = 4010;
constexpr UINT CMD_FILE_EXIT          = 4011;

constexpr UINT CMD_AUDIO_WASAPI       = 4020;
constexpr UINT CMD_AUDIO_ASIO_PANEL   = 4021;
constexpr UINT CMD_AUDIO_ASIO_REFRESH = 4022;
constexpr UINT CMD_AUDIO_TOGGLE_MIC   = 4023;
constexpr UINT CMD_AUDIO_STATUS       = 4024;
constexpr UINT CMD_AUDIO_ASIO_BASE    = 4200; // + asio driver index (up to 64)

constexpr UINT CMD_MIDI_NONE          = 4300;
constexpr UINT CMD_MIDI_REFRESH       = 4301;
constexpr UINT CMD_MIDI_SYNC_INT      = 4302;
constexpr UINT CMD_MIDI_SYNC_EXT      = 4303;
constexpr UINT CMD_MIDI_DEV_BASE      = 4310; // + midi device index
constexpr UINT CMD_MIDI_CH_BASE       = 4400; // + 0 (OMNI) .. 16

constexpr UINT CMD_BANK_A             = 4500;
constexpr UINT CMD_BANK_B             = 4501;
constexpr UINT CMD_BANK_C             = 4502;
constexpr UINT CMD_BANK_CLEAR         = 4503;
constexpr UINT CMD_GRADE_HI           = 4510;
constexpr UINT CMD_GRADE_STD          = 4511;
constexpr UINT CMD_GRADE_LONG         = 4512;
constexpr UINT CMD_GRADE_EXLG         = 4513;

constexpr UINT CMD_VIEW_75            = 4600;
constexpr UINT CMD_VIEW_100           = 4601;
constexpr UINT CMD_VIEW_125           = 4602;
constexpr UINT CMD_VIEW_150           = 4603;
constexpr UINT CMD_VIEW_ON_TOP        = 4604;

constexpr UINT CMD_HELP_SHORTCUTS     = 4700;
constexpr UINT CMD_HELP_DSP_GUIDE     = 4701;
constexpr UINT CMD_HELP_ABOUT         = 4702;

struct AppState {
    HWND hwnd = nullptr;
    HMENU hMenuBar = nullptr;
    ULONG_PTR gdiplusToken = 0;

    std::unique_ptr<Gdiplus::Bitmap> imgBase;
    std::unique_ptr<Gdiplus::Bitmap> imgLit;
    std::unique_ptr<Gdiplus::Bitmap> imgPressed;
    std::unique_ptr<Gdiplus::Bitmap> imgKnobStrip;

    std::unique_ptr<Gdiplus::Bitmap> backBuf;
    int backW = 0, backH = 0;

    Su200Engine engine;
    WasapiAudioEngine wasapi;
    AsioAudioEngine asio;
    WinMidiInput midi;

    // Audio backend tracking
    bool usingAsio = false;
    int  activeAsioIdx = -1;
    std::vector<AsioDriverDesc> asioDrivers;

    // Interactive pointer tracking
    int   pressedCtrl   = -1;
    int   draggingKnob  = -1;
    int   dragStartY    = 0;
    float dragStartVal  = 0.0f;
    bool  draggingRib   = false;
    bool  micSelected   = false;
    bool  alwaysOnTop   = false;

    std::array<bool, BTN_COUNT> keyPressed{};

    std::string flashFilePath;
    std::wstring currentProjectPath;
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

// Forward declarations
void rebuildMenuBar(HWND hwnd);
void updateWindowTitle(HWND hwnd);
bool switchToWasapi(HWND hwnd);
bool switchToAsio(HWND hwnd, int driverIdx);

// Load PNG directly from embedded Win32 RCDATA resource (falls back to assets/ on disk!)
std::unique_ptr<Gdiplus::Bitmap> loadPngResourceOrFile(UINT resId, const wchar_t* relFile) {
    std::wstring diskPath = getExeDirectory() + L"\\" + relFile;
    if (GetFileAttributesW(diskPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        auto bmp = std::make_unique<Gdiplus::Bitmap>(diskPath.c_str());
        if (bmp && bmp->GetLastStatus() == Gdiplus::Ok) return bmp;
    }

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

// ===========================================================================
// Audio Backend Switching (WASAPI <-> Native Steinberg ASIO 2.x)
// ===========================================================================
void updateWindowTitle(HWND hwnd) {
    if (!hwnd || !gApp) return;
    wchar_t title[256];
    if (gApp->usingAsio && gApp->asio.isActive()) {
        const auto& st = gApp->asio.getStatus();
        std::swprintf(
            title, 256,
            L"YAMAHA SU200 — Voyager-RK200  [ASIO: %ls @ %.1f kHz / %ld smp]",
            st.driverName.c_str(), st.sampleRate / 1000.0, st.bufferSize
        );
    } else {
        std::swprintf(title, 256, L"YAMAHA SU200 — Voyager-RK200  [WASAPI 44.1 kHz]");
    }
    SetWindowTextW(hwnd, title);
}

bool switchToWasapi(HWND hwnd) {
    if (!gApp) return false;
    gApp->asio.close();
    gApp->usingAsio = false;
    gApp->activeAsioIdx = -1;
    gApp->wasapi.start([](const float* inStereo, float* outStereo, int frames, float sr) {
        if (gApp) gApp->engine.processAudioBlock(inStereo, outStereo, frames, sr);
    });
    updateWindowTitle(hwnd);
    rebuildMenuBar(hwnd);
    return true;
}

bool switchToAsio(HWND hwnd, int driverIdx) {
    if (!gApp) return false;
    if (driverIdx < 0 || driverIdx >= (int)gApp->asioDrivers.size()) return false;

    // Stop WASAPI & any previous ASIO stream first
    gApp->wasapi.stop();
    gApp->asio.close();

    const auto& drv = gApp->asioDrivers[driverIdx];
    bool ok = gApp->asio.open(
        drv, hwnd,
        [](const float* inStereo, float* outStereo, int frames, float sr) {
            if (gApp) gApp->engine.processAudioBlock(inStereo, outStereo, frames, sr);
        },
        [hwnd]() {
            PostMessageW(hwnd, WM_APP_ASIO_RESET, 0, 0);
        }
    );

    if (!ok) {
        std::wstring msg = L"Neuspješno pokretanje ASIO drivera \"" + drv.name + L"\":\n" +
                           gApp->asio.getStatus().lastError +
                           L"\n\nVraćam se na WASAPI (Windows Audio).";
        MessageBoxW(hwnd, msg.c_str(), L"ASIO Driver Error", MB_OK | MB_ICONWARNING);
        switchToWasapi(hwnd);
        return false;
    }

    gApp->usingAsio = true;
    gApp->activeAsioIdx = driverIdx;
    updateWindowTitle(hwnd);
    rebuildMenuBar(hwnd);
    return true;
}

// ===========================================================================
// Native Windows File & Folder Dialogs
// ===========================================================================
void openLoadWavDialog(HWND hwnd, int targetPad) {
    wchar_t fileBuf[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"WAV Audio Files (*.wav)\0*.wav\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Yamaha SU200 — Import WAV to Pad";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        gApp->engine.importWavToPad(targetPad, wideToUtf8(fileBuf), gApp->engine.getDefaultRecGrade());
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
    ofn.lpstrTitle = L"Yamaha SU200 — Export Pad as WAV";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (GetSaveFileNameW(&ofn)) {
        gApp->engine.exportPadToWav(sourcePad, wideToUtf8(fileBuf));
    }
}

void openSaveProjectAsDialog(HWND hwnd) {
    wchar_t fileBuf[MAX_PATH] = L"SU200_PROJECT.su2f";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"SU200 SmartMedia Bank (*.su2f)\0*.su2f\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"su2f";
    ofn.lpstrTitle = L"Save SU200 896 KB Project / SmartMedia Bank";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (GetSaveFileNameW(&ofn)) {
        gApp->currentProjectPath = fileBuf;
        gApp->engine.saveFlashMemory(wideToUtf8(fileBuf));
    }
}

void saveCurrentProject(HWND hwnd) {
    if (!gApp->currentProjectPath.empty()) {
        gApp->engine.saveFlashMemory(wideToUtf8(gApp->currentProjectPath));
    } else {
        openSaveProjectAsDialog(hwnd);
    }
}

void openLoadProjectDialog(HWND hwnd) {
    wchar_t fileBuf[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"SU200 SmartMedia Bank (*.su2f)\0*.su2f\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Open SU200 896 KB Project / SmartMedia Bank";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        if (gApp->engine.loadFlashMemory(wideToUtf8(fileBuf))) {
            gApp->currentProjectPath = fileBuf;
        }
    }
}

void openExportBankFolderDialog(HWND hwnd) {
    BROWSEINFOW bi = {};
    bi.hwndOwner = hwnd;
    bi.lpszTitle = L"Odaberite mapu za izvoz svih padova aktivne banke kao WAV:";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t path[MAX_PATH] = {};
        if (SHGetPathFromIDListW(pidl, path)) {
            int n = gApp->engine.exportCurrentBankToWavs(wideToUtf8(path));
            wchar_t msg[256];
            std::swprintf(msg, 256, L"Izvezeno %d WAV datoteka u:\n%ls", n, path);
            MessageBoxW(hwnd, msg, L"Yamaha SU200 — Export Bank", MB_OK | MB_ICONINFORMATION);
        }
        CoTaskMemFree(pidl);
    }
}

void resizeWindowClient(HWND hwnd, float scale) {
    int cw = (int)std::round(1080.0f * scale);
    int ch = (int)std::round(cw / ASPECT_RATIO);
    RECT wr = { 0, 0, cw, ch };
    AdjustWindowRect(&wr, (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE), TRUE);
    SetWindowPos(hwnd, nullptr, 0, 0, wr.right - wr.left, wr.bottom - wr.top, SWP_NOMOVE | SWP_NOZORDER);
}

// ===========================================================================
// Complete Native Windows 11 Menu Bar (File, Audio, MIDI, Bank, View, Help)
// ===========================================================================
void rebuildMenuBar(HWND hwnd) {
    if (!hwnd || !gApp) return;

    HMENU hBar = CreateMenu();

    // --- FILE MENU ---
    HMENU hFile = CreatePopupMenu();
    AppendMenuW(hFile, MF_STRING, CMD_FILE_NEW,          L"&New Project (Clear All Banks)\tCtrl+N");
    AppendMenuW(hFile, MF_STRING, CMD_FILE_OPEN,         L"&Open Project / Bank (.su2f)...\tCtrl+O");
    AppendMenuW(hFile, MF_STRING, CMD_FILE_SAVE,         L"&Save Project / Bank (.su2f)\tCtrl+S");
    AppendMenuW(hFile, MF_STRING, CMD_FILE_SAVE_AS,      L"Save Project &As (.su2f)...\tCtrl+Shift+S");
    AppendMenuW(hFile, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hFile, MF_STRING, CMD_FILE_IMPORT_WAV,   L"&Import WAV to Selected Pad...\tCtrl+I");
    AppendMenuW(hFile, MF_STRING, CMD_FILE_EXPORT_WAV,   L"&Export Selected Pad as WAV...\tCtrl+E");
    AppendMenuW(hFile, MF_STRING, CMD_FILE_EXPORT_BANK,  L"Export Current &Bank Pads as WAV...");
    AppendMenuW(hFile, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hFile, MF_STRING, CMD_FILE_RESTORE_DEMO, L"&Restore Factory Demo Bank");
    AppendMenuW(hFile, MF_STRING, CMD_FILE_OPEN_FOLDER,  L"Open Application / SmartMedia &Folder");
    AppendMenuW(hFile, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hFile, MF_STRING, CMD_FILE_FLASH_INFO,   L"Flash &Memory Status (896 KB)...");
    AppendMenuW(hFile, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hFile, MF_STRING, CMD_FILE_EXIT,         L"E&xit\tAlt+F4");
    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hFile, L"&File");

    // --- AUDIO MENU (WASAPI + ASIO) ---
    HMENU hAudio = CreatePopupMenu();
    AppendMenuW(hAudio, MF_STRING | (!gApp->usingAsio ? MF_CHECKED : 0), CMD_AUDIO_WASAPI,
                L"Use &WASAPI (Windows Audio)");

    HMENU hAsioSub = CreatePopupMenu();
    if (gApp->asioDrivers.empty()) {
        AppendMenuW(hAsioSub, MF_STRING | MF_GRAYED, 0, L"(No 64-bit ASIO drivers installed)");
    } else {
        for (size_t i = 0; i < gApp->asioDrivers.size() && i < 64; ++i) {
            UINT fl = MF_STRING | ((gApp->usingAsio && gApp->activeAsioIdx == (int)i) ? MF_CHECKED : 0);
            AppendMenuW(hAsioSub, fl, CMD_AUDIO_ASIO_BASE + (UINT)i, gApp->asioDrivers[i].name.c_str());
        }
    }
    AppendMenuW(hAudio, MF_POPUP, (UINT_PTR)hAsioSub, L"&ASIO Driver");
    AppendMenuW(hAudio, MF_STRING | ((gApp->usingAsio && gApp->asio.isActive()) ? 0 : MF_GRAYED),
                CMD_AUDIO_ASIO_PANEL, L"Open ASIO &Control Panel...");
    AppendMenuW(hAudio, MF_STRING, CMD_AUDIO_ASIO_REFRESH, L"&Refresh ASIO Drivers");
    AppendMenuW(hAudio, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hAudio, MF_STRING | (gApp->micSelected ? MF_CHECKED : 0), CMD_AUDIO_TOGGLE_MIC,
                L"Input Source: &MIC IN Priority (Unchecked = LINE IN)");
    AppendMenuW(hAudio, MF_STRING, CMD_AUDIO_STATUS, L"Audio Engine &Status & Latency...");
    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hAudio, L"&Audio");

    // --- MIDI MENU ---
    HMENU hMidi = CreatePopupMenu();
    auto devs = WinMidiInput::listDevices();
    AppendMenuW(hMidi, MF_STRING | (gApp->midi.activeDevice() < 0 ? MF_CHECKED : 0), CMD_MIDI_NONE,
                L"(Disconnected)");
    for (size_t i = 0; i < devs.size() && i < 64; ++i) {
        UINT fl = MF_STRING | (gApp->midi.activeDevice() == (int)i ? MF_CHECKED : 0);
        AppendMenuW(hMidi, fl, CMD_MIDI_DEV_BASE + (UINT)i, devs[i].c_str());
    }
    AppendMenuW(hMidi, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMidi, MF_STRING, CMD_MIDI_REFRESH, L"&Refresh MIDI Devices");
    AppendMenuW(hMidi, MF_SEPARATOR, 0, nullptr);
    bool extSync = gApp->engine.isMidiSyncExt();
    AppendMenuW(hMidi, MF_STRING | (!extSync ? MF_CHECKED : 0), CMD_MIDI_SYNC_INT, L"Clock Sync: &Internal");
    AppendMenuW(hMidi, MF_STRING | (extSync ? MF_CHECKED : 0),  CMD_MIDI_SYNC_EXT, L"Clock Sync: &External MIDI Clock");

    HMENU hCh = CreatePopupMenu();
    int curCh = gApp->engine.getMidiChannel();
    AppendMenuW(hCh, MF_STRING | (curCh == 0 ? MF_CHECKED : 0), CMD_MIDI_CH_BASE, L"OMNI (All Channels)");
    for (int ch = 1; ch <= 16; ++ch) {
        wchar_t lbl[32];
        std::swprintf(lbl, 32, L"Channel %d", ch);
        AppendMenuW(hCh, MF_STRING | (curCh == ch ? MF_CHECKED : 0), CMD_MIDI_CH_BASE + ch, lbl);
    }
    AppendMenuW(hMidi, MF_POPUP, (UINT_PTR)hCh, L"MIDI &Channel");
    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hMidi, L"&MIDI");

    // --- BANK MENU ---
    HMENU hBank = CreatePopupMenu();
    int curBank = gApp->engine.getCurrentBank();
    AppendMenuW(hBank, MF_STRING | (curBank == 0 ? MF_CHECKED : 0), CMD_BANK_A, L"Bank &A (Pads A-1 .. A-8)");
    AppendMenuW(hBank, MF_STRING | (curBank == 1 ? MF_CHECKED : 0), CMD_BANK_B, L"Bank &B (Pads B-1 .. B-8)");
    AppendMenuW(hBank, MF_STRING | (curBank == 2 ? MF_CHECKED : 0), CMD_BANK_C, L"Bank &C (Pads C-1 .. C-8)");
    AppendMenuW(hBank, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hBank, MF_STRING, CMD_BANK_CLEAR, L"&Clear Current Bank");
    AppendMenuW(hBank, MF_SEPARATOR, 0, nullptr);

    HMENU hGrade = CreatePopupMenu();
    SampleGrade gr = gApp->engine.getDefaultRecGrade();
    AppendMenuW(hGrade, MF_STRING | (gr == GRADE_HI   ? MF_CHECKED : 0), CMD_GRADE_HI,   L"HI — 44.1 kHz (42s mono / 21s stereo)");
    AppendMenuW(hGrade, MF_STRING | (gr == GRADE_STD  ? MF_CHECKED : 0), CMD_GRADE_STD,  L"STD — 22.05 kHz (83s mono / 41s stereo)");
    AppendMenuW(hGrade, MF_STRING | (gr == GRADE_LONG ? MF_CHECKED : 0), CMD_GRADE_LONG, L"LONG — 11.025 kHz (166s mono / 83s stereo)");
    AppendMenuW(hGrade, MF_STRING | (gr == GRADE_EXLG ? MF_CHECKED : 0), CMD_GRADE_EXLG, L"EXLG — 5.5125 kHz (333s mono / 166s stereo)");
    AppendMenuW(hBank, MF_POPUP, (UINT_PTR)hGrade, L"Import / Recording &Grade");
    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hBank, L"&Bank");

    // --- VIEW MENU ---
    HMENU hView = CreatePopupMenu();
    AppendMenuW(hView, MF_STRING, CMD_VIEW_75,  L"Compact (75%)");
    AppendMenuW(hView, MF_STRING, CMD_VIEW_100, L"Standard (100%)");
    AppendMenuW(hView, MF_STRING, CMD_VIEW_125, L"Large (125%)");
    AppendMenuW(hView, MF_STRING, CMD_VIEW_150, L"Extra Large (150%)");
    AppendMenuW(hView, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hView, MF_STRING | (gApp->alwaysOnTop ? MF_CHECKED : 0), CMD_VIEW_ON_TOP, L"Always on &Top");
    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hView, L"&View");

    // --- HELP MENU ---
    HMENU hHelp = CreatePopupMenu();
    AppendMenuW(hHelp, MF_STRING, CMD_HELP_SHORTCUTS, L"&Keyboard Shortcuts...");
    AppendMenuW(hHelp, MF_STRING, CMD_HELP_DSP_GUIDE, L"Yamaha SU200 &DSP & Workflow Guide...");
    AppendMenuW(hHelp, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hHelp, MF_STRING, CMD_HELP_ABOUT,     L"&About Voyager-RK200...");
    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hHelp, L"&Help");

    HMENU oldMenu = gApp->hMenuBar;
    SetMenu(hwnd, hBar);
    gApp->hMenuBar = hBar;
    DrawMenuBar(hwnd);
    if (oldMenu) DestroyMenu(oldMenu);
}

void handleMenuCommand(HWND hwnd, UINT cmd) {
    if (!gApp) return;

    switch (cmd) {
        case CMD_FILE_NEW:
            if (MessageBoxW(hwnd, L"Obrisati sve semplove u sve 3 banke (A, B, C)?",
                            L"New Project", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                gApp->engine.clearAllBanks();
                gApp->currentProjectPath.clear();
            }
            break;
        case CMD_FILE_OPEN:
            openLoadProjectDialog(hwnd);
            break;
        case CMD_FILE_SAVE:
            saveCurrentProject(hwnd);
            break;
        case CMD_FILE_SAVE_AS:
            openSaveProjectAsDialog(hwnd);
            break;
        case CMD_FILE_IMPORT_WAV:
            openLoadWavDialog(hwnd, gApp->engine.getSelectedPad());
            break;
        case CMD_FILE_EXPORT_WAV:
            openSaveWavDialog(hwnd, gApp->engine.getSelectedPad());
            break;
        case CMD_FILE_EXPORT_BANK:
            openExportBankFolderDialog(hwnd);
            break;
        case CMD_FILE_RESTORE_DEMO:
            gApp->engine.resetToFactoryDemo();
            gApp->currentProjectPath.clear();
            break;
        case CMD_FILE_OPEN_FOLDER:
            ShellExecuteW(hwnd, L"open", getExeDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        case CMD_FILE_FLASH_INFO: {
            int used = gApp->engine.getFlashBytesUsed();
            int freeB = std::max(0, FLASH_MEMORY_BYTES - used);
            wchar_t msg[384];
            std::swprintf(
                msg, 384,
                L"Yamaha SU200 Interna Flash Memorija (896 KB)\n\n"
                L"Iskorišteno: %d KB (%.1f%%)\n"
                L"Slobodno: %d KB\n\n"
                L"Preostalo vrijeme snimanja (Mono):\n"
                L"  HI (44.1 kHz): %.1f s\n"
                L"  STD (22.05 kHz): %.1f s\n"
                L"  LONG (11.025 kHz): %.1f s\n"
                L"  EXLG (5.5125 kHz): %.1f s",
                used / 1024, (100.0 * used) / FLASH_MEMORY_BYTES, freeB / 1024,
                (freeB * 2.0) / 44100.0,
                (freeB * 2.0) / 22050.0,
                (freeB * 2.0) / 11025.0,
                (freeB * 2.0) / 5512.5
            );
            MessageBoxW(hwnd, msg, L"Flash Memory Status", MB_OK | MB_ICONINFORMATION);
            break;
        }
        case CMD_FILE_EXIT:
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            break;

        // --- AUDIO ---
        case CMD_AUDIO_WASAPI:
            switchToWasapi(hwnd);
            break;
        case CMD_AUDIO_ASIO_PANEL:
            if (gApp->usingAsio && gApp->asio.isActive()) {
                gApp->asio.openControlPanel();
            }
            break;
        case CMD_AUDIO_ASIO_REFRESH:
            gApp->asioDrivers = AsioAudioEngine::enumerateDrivers();
            rebuildMenuBar(hwnd);
            break;
        case CMD_AUDIO_TOGGLE_MIC:
            gApp->micSelected = !gApp->micSelected;
            gApp->engine.setMicInputActive(gApp->micSelected);
            rebuildMenuBar(hwnd);
            break;
        case CMD_AUDIO_STATUS: {
            wchar_t msg[512];
            if (gApp->usingAsio && gApp->asio.isActive()) {
                const auto& st = gApp->asio.getStatus();
                double inMs  = (st.sampleRate > 0) ? (1000.0 * st.inputLatency / st.sampleRate) : 0.0;
                double outMs = (st.sampleRate > 0) ? (1000.0 * st.outputLatency / st.sampleRate) : 0.0;
                std::swprintf(
                    msg, 512,
                    L"Aktivni audio driver: ASIO 2.x\n"
                    L"Uređaj: %ls\n"
                    L"Sample Rate: %.0f Hz\n"
                    L"Buffer Size: %ld samples\n"
                    L"Kanali: %ld In / %ld Out\n"
                    L"Latencija: %.2f ms In / %.2f ms Out",
                    st.driverName.c_str(), st.sampleRate, st.bufferSize,
                    st.inputChannels, st.outputChannels, inMs, outMs
                );
            } else {
                std::swprintf(
                    msg, 512,
                    L"Aktivni audio driver: WASAPI (Windows Shared Mode)\n"
                    L"Sample Rate: 44100 Hz (Stereo Float32)\n"
                    L"Audio Capture (Mic/Line In): %ls\n"
                    L"Pronađeno 64-bit ASIO drivera: %zu",
                    gApp->wasapi.isCaptureActive() ? L"Aktivan" : L"Nema ulaznog uređaja",
                    gApp->asioDrivers.size()
                );
            }
            MessageBoxW(hwnd, msg, L"Audio Engine Status", MB_OK | MB_ICONINFORMATION);
            break;
        }

        // --- MIDI ---
        case CMD_MIDI_NONE:
            gApp->midi.close();
            rebuildMenuBar(hwnd);
            break;
        case CMD_MIDI_REFRESH:
            rebuildMenuBar(hwnd);
            break;
        case CMD_MIDI_SYNC_INT:
            gApp->engine.setMidiSyncExt(false);
            rebuildMenuBar(hwnd);
            break;
        case CMD_MIDI_SYNC_EXT:
            gApp->engine.setMidiSyncExt(true);
            rebuildMenuBar(hwnd);
            break;

        // --- BANK & GRADE ---
        case CMD_BANK_A: gApp->engine.onControlDown(BTN_BANK_A); rebuildMenuBar(hwnd); break;
        case CMD_BANK_B: gApp->engine.onControlDown(BTN_BANK_B); rebuildMenuBar(hwnd); break;
        case CMD_BANK_C: gApp->engine.onControlDown(BTN_BANK_C); rebuildMenuBar(hwnd); break;
        case CMD_BANK_CLEAR:
            if (MessageBoxW(hwnd, L"Obrisati sve padove u trenutno aktivnoj banci?",
                            L"Clear Bank", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                gApp->engine.clearCurrentBank();
            }
            break;
        case CMD_GRADE_HI:   gApp->engine.setDefaultRecGrade(GRADE_HI);   rebuildMenuBar(hwnd); break;
        case CMD_GRADE_STD:  gApp->engine.setDefaultRecGrade(GRADE_STD);  rebuildMenuBar(hwnd); break;
        case CMD_GRADE_LONG: gApp->engine.setDefaultRecGrade(GRADE_LONG); rebuildMenuBar(hwnd); break;
        case CMD_GRADE_EXLG: gApp->engine.setDefaultRecGrade(GRADE_EXLG); rebuildMenuBar(hwnd); break;

        // --- VIEW ---
        case CMD_VIEW_75:  resizeWindowClient(hwnd, 0.75f); break;
        case CMD_VIEW_100: resizeWindowClient(hwnd, 1.00f); break;
        case CMD_VIEW_125: resizeWindowClient(hwnd, 1.25f); break;
        case CMD_VIEW_150: resizeWindowClient(hwnd, 1.50f); break;
        case CMD_VIEW_ON_TOP:
            gApp->alwaysOnTop = !gApp->alwaysOnTop;
            SetWindowPos(hwnd, gApp->alwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST,
                         0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            rebuildMenuBar(hwnd);
            break;

        // --- HELP ---
        case CMD_HELP_SHORTCUTS:
            MessageBoxW(
                hwnd,
                L"Tipkovničke kratice:\n\n"
                L"  1 - 8 : Padovi 1..8 (povucite .wav iz Explorera na bilo koji pad!)\n"
                L"  9 / I : AUDIO IN uključivanje\n"
                L"  A / B / C : Banka A / B / C\n"
                L"  L : Loop-Track Play (Automatska sinkronizacija BPM-a)\n"
                L"  Space : Start / Stop\n"
                L"  R : Rec   |   M : Resample   |   T : Tap Tempo\n"
                L"  Q W E / Z X V : 6 DSP Efekata\n"
                L"  S : Scratch (koristite vertikalni Ribbon Controller!)\n"
                L"  J : Job   |   Esc : Exit   |   H / Shift : Hold\n"
                L"  - / + : BPM / -1 NO / +1 YES\n\n"
                L"File kratice: Ctrl+N (New), Ctrl+O (Open), Ctrl+S (Save),\n"
                L"Ctrl+I (Import WAV), Ctrl+E (Export WAV)",
                L"Keyboard Shortcuts — Yamaha SU200",
                MB_OK | MB_ICONINFORMATION
            );
            break;
        case CMD_HELP_DSP_GUIDE:
            MessageBoxW(
                hwnd,
                L"Yamaha SU200 DSP Arhitektura:\n\n"
                L"• 4-bit ADPCM & 4 Grade-a: HI (44.1 kHz), STD (22.05 kHz), LONG (11.025 kHz), EXLG (5.5125 kHz)\n"
                L"• 6 glasova polifonije (mono) / 3 glasa (stereo) / 4 glasa u SCRATCH načinu\n"
                L"• LOOP REMIX: Dijeli loop na 8/16 dijelova, preslaguje redoslijed (TYPE) i obrće dijelove (VARI)\n"
                L"• SLICE: 16 ritmičkih groove gate uzoraka (TYPE) s trajanjem vrata (GATE TIME)\n"
                L"• TECH MOD: Rezonantni LFO filter + metalni comb/ring-mod (LFO / MOD SPEED)\n"
                L"• DIST/LO-FI: Redukcija sample-ratea/bita (LO-FI) + distorzija s low-pass filterom (DRIVE)\n"
                L"• DELAY: Tempo-sinkronizirani echo (DELAY LEVEL / TIME) s tape-glide efektom\n"
                L"• FILTER: 24 dB/oct ZDF rezonantni low-pass ladder filter (RESONANCE / CUTOFF)\n"
                L"• RIBBON CONTROLLER: Vinil SCRATCH, TIME stretch ili modulacija aktivnog efekta!",
                L"Yamaha SU200 DSP Guide",
                MB_OK | MB_ICONINFORMATION
            );
            break;
        case CMD_HELP_ABOUT:
            MessageBoxW(
                hwnd,
                L"Voyager-RK200 — Yamaha SU200 Sampling Unit Emulator\n"
                L"Version 2.0 (Windows 11 Standalone x64)\n\n"
                L"• Blender 4.0 Cycles 3D fotorealistično sučelje\n"
                L"• Native Steinberg ASIO 2.x + WASAPI Low-Latency Audio\n"
                L"• Native WinMM MIDI In (24 bijele tipke C1..E4 + MIDI Clock)\n"
                L"• 896 KB neproširiva Flash memorija (4-bit ADPCM)",
                L"About Voyager-RK200",
                MB_OK | MB_ICONINFORMATION
            );
            break;

        default:
            // ASIO driver selection
            if (cmd >= CMD_AUDIO_ASIO_BASE && cmd < CMD_AUDIO_ASIO_BASE + 64) {
                switchToAsio(hwnd, (int)(cmd - CMD_AUDIO_ASIO_BASE));
            }
            // MIDI device selection
            else if (cmd >= CMD_MIDI_DEV_BASE && cmd < CMD_MIDI_DEV_BASE + 64) {
                UINT devIdx = cmd - CMD_MIDI_DEV_BASE;
                gApp->midi.open(devIdx, [](uint8_t st, uint8_t d1, uint8_t d2) {
                    if (gApp) gApp->engine.handleMidiMessage(st, d1, d2);
                });
                rebuildMenuBar(hwnd);
            }
            // MIDI channel selection
            else if (cmd >= CMD_MIDI_CH_BASE && cmd <= CMD_MIDI_CH_BASE + 16) {
                gApp->engine.setMidiChannel((int)(cmd - CMD_MIDI_CH_BASE));
                rebuildMenuBar(hwnd);
            }
            break;
    }
}

void showContextMenu(HWND hwnd, int screenX, int screenY) {
    HMENU hMenu = CreatePopupMenu();
    AppendMenuW(hMenu, MF_STRING, CMD_FILE_IMPORT_WAV,   L"SmartMedia Card: Import WAV to Selected Pad...");
    AppendMenuW(hMenu, MF_STRING, CMD_FILE_EXPORT_WAV,   L"SmartMedia Card: Export Selected Pad as WAV...");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, CMD_FILE_OPEN,         L"Open 896 KB Project / Bank (.su2f)...");
    AppendMenuW(hMenu, MF_STRING, CMD_FILE_SAVE_AS,      L"Save 896 KB Project / Bank (.su2f)...");
    AppendMenuW(hMenu, MF_STRING, CMD_FILE_RESTORE_DEMO, L"Restore Factory Demo Bank");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING | (!gApp->usingAsio ? MF_CHECKED : 0), CMD_AUDIO_WASAPI, L"Audio: WASAPI (Windows Audio)");
    for (size_t i = 0; i < gApp->asioDrivers.size() && i < 16; ++i) {
        std::wstring lbl = L"Audio ASIO: " + gApp->asioDrivers[i].name;
        UINT fl = MF_STRING | ((gApp->usingAsio && gApp->activeAsioIdx == (int)i) ? MF_CHECKED : 0);
        AppendMenuW(hMenu, fl, CMD_AUDIO_ASIO_BASE + (UINT)i, lbl.c_str());
    }
    if (gApp->usingAsio && gApp->asio.isActive()) {
        AppendMenuW(hMenu, MF_STRING, CMD_AUDIO_ASIO_PANEL, L"Open ASIO Control Panel...");
    }
    UINT cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                              screenX, screenY, 0, hwnd, nullptr);
    DestroyMenu(hMenu);
    if (cmd) handleMenuCommand(hwnd, cmd);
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

    // 3. Blender 3D 64-Frame Rotating Fluted Knobs
    if (gApp->imgKnobStrip) {
        for (int k = 0; k < KNOB_COUNT; ++k) {
            float val = gApp->engine.getKnob(k);
            int frame = std::clamp((int)std::round(val * (KNOB_FRAMES - 1)), 0, KNOB_FRAMES - 1);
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

    // 4. Live Backlit Green Yamaha SU200 LCD Display (with live 1-2-3-4 Beat Display!)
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

    // 5. Ribbon Controller tactile touch indicator glow
    if (gApp->engine.isRibbonTouching()) {
        float ry = (RIBBON_RECT.v1 - gApp->engine.getRibbonPos() * (RIBBON_RECT.v1 - RIBBON_RECT.v0)) * fh;
        float rx0 = (RIBBON_RECT.u0 + 0.008f) * fw;
        float rw  = (RIBBON_RECT.u1 - RIBBON_RECT.u0 - 0.016f) * fw;
        Gdiplus::SolidBrush glow(Gdiplus::Color(150, 255, 160, 75));
        g.FillRectangle(&glow, rx0, ry - 4.0f, rw, 8.0f);
    }

    Gdiplus::Graphics screenG(hdc);
    screenG.DrawImage(gApp->backBuf.get(), 0, 0);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            DragAcceptFiles(hwnd, TRUE);
            SetTimer(hwnd, TIMER_UI_REFRESH, 16, nullptr);
            return 0;

        case WM_COMMAND:
            handleMenuCommand(hwnd, LOWORD(wParam));
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_UI_REFRESH) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            renderFrame(hwnd, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        // Lock window resizing to exact 257:210 Yamaha SU200 hardware aspect ratio (accounting for Menu Bar!)
        case WM_SIZING: {
            RECT* r = reinterpret_cast<RECT*>(lParam);
            RECT adj = { 0, 0, 0, 0 };
            AdjustWindowRect(&adj, (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE), TRUE);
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

            int k = hitKnob(u, v);
            if (k >= 0) {
                gApp->draggingKnob = k;
                gApp->dragStartY = GET_Y_LPARAM(lParam);
                gApp->dragStartVal = gApp->engine.getKnob(k);
                return 0;
            }
            if (hitRect(u, v, RIBBON_RECT, 0.004f)) {
                gApp->draggingRib = true;
                float pos01 = 1.0f - (v - RIBBON_RECT.v0) / (RIBBON_RECT.v1 - RIBBON_RECT.v0);
                gApp->engine.onRibbonDown(pos01);
                return 0;
            }
            int c = hitControl(u, v);
            if (c >= 0) {
                gApp->pressedCtrl = c;
                gApp->engine.onControlDown(c);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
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
            if (gApp->draggingKnob >= 0) gApp->draggingKnob = -1;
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
                    gApp->engine.importWavToPad(p, wideToUtf8(path), gApp->engine.getDefaultRecGrade());
                }
            }
            DragFinish(hDrop);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_KEYDOWN: {
            if (lParam & (1 << 30)) return 0;
            bool ctrlDown  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool shiftDown = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (ctrlDown) {
                if (wParam == 'N') { handleMenuCommand(hwnd, CMD_FILE_NEW); return 0; }
                if (wParam == 'O') { handleMenuCommand(hwnd, CMD_FILE_OPEN); return 0; }
                if (wParam == 'S') { handleMenuCommand(hwnd, shiftDown ? CMD_FILE_SAVE_AS : CMD_FILE_SAVE); return 0; }
                if (wParam == 'I') { handleMenuCommand(hwnd, CMD_FILE_IMPORT_WAV); return 0; }
                if (wParam == 'E') { handleMenuCommand(hwnd, CMD_FILE_EXPORT_WAV); return 0; }
                return 0;
            }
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

        case WM_APP_SAVE_WAV:
            openSaveWavDialog(hwnd, (int)wParam);
            return 0;

        case WM_APP_LOAD_WAV:
            openLoadWavDialog(hwnd, (int)wParam);
            return 0;

        case WM_APP_ASIO_RESET:
            if (gApp && gApp->usingAsio && gApp->activeAsioIdx >= 0) {
                switchToAsio(hwnd, gApp->activeAsioIdx);
            }
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_UI_REFRESH);
            if (gApp) {
                gApp->engine.saveFlashMemory(gApp->flashFilePath);
                gApp->midi.close();
                gApp->asio.close();
                gApp->wasapi.stop();
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
    // STA COM initialization on UI thread (required by Steinberg ASIO 2.x drivers & Shell folder dialogs!)
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // Enable crisp Per-Monitor-V2 DPI scaling on Windows 11
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
        auto fn = reinterpret_cast<SetDpiCtxFn>(reinterpret_cast<void*>(GetProcAddress(hUser32, "SetProcessDpiAwarenessContext")));
        if (fn) fn((HANDLE)-4);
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

    // Discover installed 64-bit Windows ASIO drivers
    app.asioDrivers = AsioAudioEngine::enumerateDrivers();

    // Load saved non-volatile 896 KB Flash memory if present next to .exe
    app.flashFilePath = wideToUtf8(getExeDirectory() + L"\\su200_flash.bin");
    app.engine.loadFlashMemory(app.flashFilePath);

    // Connect JOB -> SAVE / LOAD buttons asynchronously to native Windows file dialogs
    app.engine.onRequestSaveDialog = [&](int padIdx) {
        PostMessageW(app.hwnd, WM_APP_SAVE_WAV, (WPARAM)padIdx, 0);
    };
    app.engine.onRequestLoadDialog = [&](int padIdx) {
        PostMessageW(app.hwnd, WM_APP_LOAD_WAV, (WPARAM)padIdx, 0);
    };

    // Auto-open first MIDI In device if connected
    if (midiInGetNumDevs() > 0) {
        app.midi.open(0, [&](uint8_t st, uint8_t d1, uint8_t d2) {
            app.engine.handleMidiMessage(st, d1, d2);
        });
    }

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

    int initW = 1080;
    int initH = (int)std::round(initW / ASPECT_RATIO);
    RECT wr = { 0, 0, initW, initH };
    DWORD style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&wr, style, TRUE); // TRUE accounts for the native File/Audio/MIDI menu bar!

    app.hwnd = CreateWindowExW(
        0, wc.lpszClassName,
        L"YAMAHA SU200 — Voyager-RK200",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        nullptr, nullptr, hInst, nullptr
    );

    // Attach File/Audio/MIDI/Bank/View/Help menu bar & start WASAPI (user can switch to any ASIO driver in Audio menu!)
    rebuildMenuBar(app.hwnd);
    switchToWasapi(app.hwnd);

    ShowWindow(app.hwnd, nCmdShow);
    UpdateWindow(app.hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    app.backBuf.reset();
    app.imgBase.reset();
    app.imgLit.reset();
    app.imgPressed.reset();
    app.imgKnobStrip.reset();
    Gdiplus::GdiplusShutdown(app.gdiplusToken);
    CoUninitialize();
    gApp = nullptr;
    return 0;
}
