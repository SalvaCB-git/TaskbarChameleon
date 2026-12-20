// Names, settings and helpers shared by the resident, the settings window and the Explorer DLL.
#pragma once
#include <windows.h>
#include "version.h"

#ifndef APP                               // test/tap.bat uses another name to stay away from the real one
#define APP L"TaskbarChameleon"
#endif
#define WIDEN2(s) L##s
#define WIDEN(s) WIDEN2(s)

// Contract with the DLL. Explorer may still hold the DLL of a previous version, so never rename these.
constexpr wchar_t kTapMutex[] = L"Local\\" APP L".Tap";    // exists while the DLL is inside Explorer
constexpr wchar_t kTapWake[]  = L"Local\\" APP L".Wake";   // makes it read the resident's state again
// The resident is the window of class APP; its GWLP_USERDATA is 1 while the taskbar background must be hidden.
// {674793C2-EADE-413A-9202-52A8CBB4F109}
constexpr CLSID kTapClsid = {0x674793c2, 0xeade, 0x413a, {0x92, 0x02, 0x52, 0xa8, 0xcb, 0xb4, 0xf1, 0x09}};

constexpr wchar_t kSettingsClass[] = APP L".Settings";
constexpr UINT WM_RELOAD = WM_APP + 2;                     // settings window -> resident: read the registry again

constexpr wchar_t kAppKey[]   = L"Software\\" APP;
constexpr wchar_t kRulesKey[] = L"Software\\" APP L"\\Rules";   // value name = executable, data = Rule
enum Style : DWORD { STYLE_CLEAR, STYLE_TINT, STYLE_UNTOUCHED };
enum Rule : DWORD { RULE_WHITE, RULE_BLACK, RULE_KEEP, RULE_NONE };

inline DWORD RegRead(const wchar_t* key, const wchar_t* val, DWORD def) {
    DWORD v = def, cb = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, key, val, RRF_RT_REG_DWORD, nullptr, &v, &cb) ? def : v;
}
inline void RegWrite(const wchar_t* key, const wchar_t* val, DWORD v) {
    RegSetKeyValueW(HKEY_CURRENT_USER, key, val, REG_DWORD, &v, sizeof v);
}

struct Settings {
    DWORD style, tint, opacity;           // tint is a COLORREF, opacity a percentage
    DWORD blackAt, whiteAt, delay;        // luminance 0-255 and milliseconds
    DWORD broadcast, tray, paused;
    DWORD trim, margin;                   // active area only around the icons, plus this at each side (96 dpi pixels)

    void Load() {                         // the registry can hold anything: bring every value into range
        const auto get = [](const wchar_t* val, DWORD def, DWORD lo, DWORD hi) {
            const DWORD v = RegRead(kAppKey, val, def);
            return v < lo ? lo : v > hi ? hi : v;
        };
        style     = get(L"Style", STYLE_CLEAR, STYLE_CLEAR, STYLE_UNTOUCHED);
        tint      = get(L"Tint", RGB(0, 0, 0), 0, 0xFFFFFF);
        opacity   = get(L"Opacity", 40, 0, 100);
        blackAt   = get(L"BlackAt", 150, 10, 250);
        whiteAt   = get(L"WhiteAt", 110, 0, blackAt - 10);      // the gap is the hysteresis
        delay     = get(L"DelayMs", 300, 100, 1000);
        broadcast = get(L"Broadcast", 1, 0, 1);
        tray      = get(L"TrayIcon", 1, 0, 1);
        paused    = get(L"Paused", 0, 0, 1);
        trim      = get(L"Trim", 0, 0, 1);
        margin    = get(L"TrimMargin", 12, 0, 300);
    }
};

// File name of the program that owns a window. Store apps live inside ApplicationFrameHost.exe.
inline bool ExeName(HWND hwnd, wchar_t (&name)[MAX_PATH]) {
    for (int frame = 0; frame < 2; frame++) {
        DWORD pid = 0, n = MAX_PATH;
        GetWindowThreadProcessId(hwnd, &pid);
        const HANDLE p = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
        if (!p) return false;
        wchar_t path[MAX_PATH];
        const bool ok = QueryFullProcessImageNameW(p, 0, path, &n);
        CloseHandle(p);
        if (!ok) return false;
        while (n && path[n - 1] != L'\\') n--;
        lstrcpyW(name, path + n);
        if (lstrcmpiW(name, L"ApplicationFrameHost.exe")) return true;
        const HWND app = FindWindowExW(hwnd, nullptr, L"Windows.UI.Core.CoreWindow", nullptr);
        if (!app) return true;
        hwnd = app;
    }
    return true;
}
