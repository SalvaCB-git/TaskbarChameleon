// End-to-end test on the real taskbar. It puts a coloured strip behind the taskbar, unfolds it with Win+B,
// drives the settings window and checks the theme and the pixels. It waits until nobody is using the computer
// and gives your settings back at the end. Run it, hands off, with TaskbarChameleon open:
//   g++ -Os -static -municode -DUNICODE -D_WIN32_WINNT=0x0A00 test/scenario.cpp -o bin/scenario.exe -lgdi32 -ladvapi32 -lshell32
//   bin\scenario.exe path\to\TaskbarChameleon.exe
#include "../src/common.h"
#include "../src/resource.h"
#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <initializer_list>

static const wchar_t* g_exe;
static HWND  g_bar, g_strip, g_dlg;
static RECT  g_rc;                        // taskbar, unfolded
static int   g_bottom, g_bad, g_notices;
static HBRUSH g_brush;

static DWORD Theme() { return RegRead(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", 9); }
static DWORD Saved() { return RegRead(kAppKey, L"OriginalSystemUsesLightTheme", 9); }
static void Pump(DWORD ms) {
    MSG m;
    for (const DWORD t = GetTickCount(); GetTickCount() - t < ms; Sleep(5))
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
}
static void Check(bool ok, const char* what) { g_bad += !ok; printf("  %-6s %s\n", ok ? "ok" : "FAILED", what); }
static void Until(bool (*ready)(), const char* what, DWORD limit = 4000) {
    const DWORD t = GetTickCount();
    while (!ready() && GetTickCount() - t < limit) Pump(20);
    const DWORD ms = GetTickCount() - t;
    Check(ready(), what);
    printf("         %lu ms, theme %lu\n", ms, Theme());
}
static void Idle() {
    for (;;) {
        LASTINPUTINFO l = {sizeof l, 0};
        GetLastInputInfo(&l);
        if (GetTickCount() - l.dwTime > 5000) return;
        Pump(100);
    }
}
static void WinB() {
    INPUT i[4] = {};
    for (auto& x : i) x.type = INPUT_KEYBOARD;
    i[0].ki.wVk = i[3].ki.wVk = VK_LWIN;
    i[1].ki.wVk = i[2].ki.wVk = 'B';
    i[2].ki.dwFlags = i[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, i, sizeof *i);
}
static void Nudge() {                     // input without movement: what the scroll watch waits for
    INPUT i = {};
    i.type = INPUT_MOUSE; i.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &i, sizeof i);
}
static void Strip(int r, int g, int b) {
    RECT now;
    GetWindowRect(g_bar, &now);           // something took the focus and it folded: unfold it again
    if (now.top >= g_bottom - 4) { puts("  (taskbar folded)"); WinB(); Pump(800); }
    if (g_brush) DeleteObject(g_brush);
    g_brush = CreateSolidBrush(RGB(r, g, b));
    SetClassLongPtrW(g_strip, GCLP_HBRBACKGROUND, reinterpret_cast<LONG_PTR>(g_brush));
    SetWindowPos(g_strip, g_bar, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    RedrawWindow(g_strip, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_UPDATENOW);
    Nudge();
}
static COLORREF BarPixel() {              // second row of the taskbar, in its empty left end
    const HDC s = GetDC(nullptr);
    const COLORREF c = GetPixel(s, g_rc.left + 3, g_bottom - (g_rc.bottom - g_rc.top) + 1);
    ReleaseDC(nullptr, s);
    return c;
}
static bool PixelIs(int r, int g, int b) {
    const COLORREF c = BarPixel();
    const auto close = [](int x, int y) { return abs(x - y) <= 6; };
    return close(GetRValue(c), r) && close(GetGValue(c), g) && close(GetBValue(c), b);
}

// ---------------------------------------------------------------- Settings window, driven like a user would
static void Command(int id, int code = 0) {
    SendMessageW(g_dlg, WM_COMMAND, MAKEWPARAM(id, code), reinterpret_cast<LPARAM>(GetDlgItem(g_dlg, id)));
}
static void Tick(int id, bool on) { SendDlgItemMessageW(g_dlg, id, BM_SETCHECK, on, 0); Command(id); }
static void Choose(int id, int n) { SendDlgItemMessageW(g_dlg, id, CB_SETCURSEL, n, 0); Command(id, CBN_SELCHANGE); }
static void Slide(int id, int v) {
    SendDlgItemMessageW(g_dlg, id, TBM_SETPOS, TRUE, v);
    SendMessageW(g_dlg, WM_HSCROLL, TB_ENDTRACK, reinterpret_cast<LPARAM>(GetDlgItem(g_dlg, id)));
}
static void SetRule(const wchar_t* exe, int rule) {
    SendDlgItemMessageW(g_dlg, IDC_EXE, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(exe));
    Choose(IDC_RULE, rule);
    Command(IDC_ADD);
}
static HANDLE Run(const wchar_t* args) {  // without taking the focus away from the taskbar
    wchar_t cmd[2 * MAX_PATH];
    wsprintfW(cmd, L"\"%s\" %s", g_exe, args);
    STARTUPINFOW si = {};
    si.cb = sizeof si; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_SHOWNOACTIVATE;
    PROCESS_INFORMATION pi = {};
    CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
    return pi.hProcess;
}
static bool TrayIconThere() {
    NOTIFYICONIDENTIFIER id = {};
    id.cbSize = sizeof id; id.hWnd = FindWindowW(APP, nullptr); id.uID = 1;
    RECT r;
    return SUCCEEDED(Shell_NotifyIconGetRect(&id, &r));
}
static LRESULT CALLBACK StripProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_SETTINGCHANGE && l && !lstrcmpW(reinterpret_cast<const wchar_t*>(l), L"ImmersiveColorSet")) g_notices++;
    return DefWindowProcW(h, m, w, l);
}

static bool Black() { return Theme() == 1; }
static bool White() { return Theme() == 0; }
static bool SeeThrough() { return PixelIs(255, 255, 255); }
static bool Painted() { return !PixelIs(0, 0, 0); }

static void Colours() {
    puts("icon colour");
    Strip(255, 255, 255); Until(Black, "white background, black icons");
    Until(SeeThrough, "the taskbar shows what is behind it");
    Strip(0, 0, 0);       Until(White, "black background, white icons");
    Strip(130, 130, 130); Pump(2500); Check(White(), "middle grey changes nothing (from white)");
    Strip(250, 250, 250); Until(Black, "almost white, black icons");
    Strip(130, 130, 130); Pump(2500); Check(Black(), "middle grey changes nothing (from black)");
}
static void Sensitivity() {
    puts("sensitivity");
    Slide(IDC_WHITEAT, 135); Until(White, "white threshold raised above the grey");
    Slide(IDC_BLACKAT, 120); Until(Black, "black threshold lowered below the grey");
    Check(RegRead(kAppKey, L"WhiteAt", 0) == 110, "it pushed the white threshold down to keep the gap");
    for (int ms : {1000, 100}) {
        Slide(IDC_DELAY, ms); Strip(255, 255, 255); Pump(3000);
        SetWindowTextW(g_strip, L"");
        Strip(0, 0, 0);
        printf("  delay %d ms\n", ms);
        Until(White, "changes");
    }
    Slide(IDC_DELAY, 300); Slide(IDC_BLACKAT, 150); Slide(IDC_WHITEAT, 110);
}
static void Styles() {
    puts("taskbar style");
    RegWrite(kAppKey, L"Tint", RGB(255, 0, 0));              // the colour dialog writes just this
    Slide(IDC_OPACITY, 50); Choose(IDC_STYLE, STYLE_TINT);
    Strip(255, 255, 255); Pump(1500);
    Check(PixelIs(255, 128, 128), "half red tint over white");
    Choose(IDC_STYLE, STYLE_UNTOUCHED); Strip(0, 0, 0);
    Until(White, "untouched: samples above the taskbar, black");
    Check(Painted(), "untouched: Windows paints its background");
    Strip(255, 255, 255); Until(Black, "untouched: samples above the taskbar, white");
    Choose(IDC_STYLE, STYLE_CLEAR); Until(SeeThrough, "transparent again without loading anything");
}
static void Rules(const wchar_t* app) {
    printf("rules for %ls\n", app);
    SetRule(app, RULE_WHITE); Until(White, "always white, over white");
    Strip(0, 0, 0);
    SetRule(app, RULE_BLACK); Until(Black, "always black, over black");
    SetRule(app, RULE_KEEP);  Pump(2500); Check(Black(), "do not change");
    Command(IDC_RULES, LBN_SELCHANGE); Command(IDC_REMOVE); Until(White, "rule removed: follows the background");
    Check(RegRead(kRulesKey, app, 9) == 9, "nothing left in the registry");
}
static bool Active(HWND bar, int x) {     // x from the left end of the taskbar
    const HRGN rgn = CreateRectRgn(0, 0, 0, 0);
    const bool in = GetWindowRgn(bar, rgn) == ERROR || PtInRegion(rgn, x, 0);   // folded, only its first rows are in the region of Explorer
    DeleteObject(rgn);
    return in;
}
static void ActiveArea() {
    puts("active area");
    const int y = g_bottom - (g_rc.bottom - g_rc.top) / 2;
    const auto behind = [&](int x) { return GetAncestor(WindowFromPoint({g_rc.left + x, y}), GA_ROOT) == g_strip; };
    Strip(255, 255, 255);
    Tick(IDC_TRIM, false); Pump(300); Check(!behind(100), "off: the empty end takes the click");
    Slide(IDC_MARGIN, 0); Tick(IDC_TRIM, true); Pump(300); Strip(255, 255, 255);
    Check(behind(100), "on: the click reaches the window behind");
    Check(!behind(g_rc.right - g_rc.left - 60), "on: the clock still takes it");
    STARTUPINFOW si = {}; si.cb = sizeof si; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_SHOWNOACTIVATE;
    PROCESS_INFORMATION pi = {};
    wchar_t cmd[] = L"charmap.exe";
    for (int step = 0; step < 3; step++) {                   // the icons move when an app opens and when it closes
        if (step == 1) CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
        if (step == 2) TerminateProcess(pi.hProcess, 0);
        Pump(2500);
        for (const wchar_t* cls : {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"}) {
            const HWND bar = FindWindowW(cls, nullptr), start = bar ? FindWindowExW(bar, nullptr, L"Start", nullptr) : nullptr;
            if (!start) continue;
            RECT r, t;
            GetWindowRect(bar, &r); GetWindowRect(start, &t);
            const int w = r.right - r.left, x = t.left - r.left;
            printf("  %ls, icons from %d to %d of %d\n", cls, x, w - x, w);
            if (x <= 0) { puts("  (Explorer does not know where its icons are)"); continue; }
            MONITORINFO mi = {}; mi.cbSize = sizeof mi;
            GetMonitorInfoW(MonitorFromPoint({(r.left + r.right) / 2, r.top}, MONITOR_DEFAULTTONEAREST), &mi);
            if (r.top >= mi.rcMonitor.bottom - 4) { Check(Active(bar, 5), "folded: the whole edge unfolds it"); continue; }
            Check(Active(bar, x + 1) && Active(bar, w / 2) && Active(bar, w - x - 2) && Active(bar, w - 5), "every icon and the clock are inside");
            Check(!Active(bar, x - 2) && !Active(bar, w - x + 2), "and nothing else next to them");
        }
    }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    RECT t; GetWindowRect(FindWindowExW(g_bar, nullptr, L"Start", nullptr), &t);
    const int m = MulDiv(100, GetDpiForWindow(g_bar), 96), x = t.left - g_rc.left;
    Slide(IDC_MARGIN, 100); Pump(300); Check(Active(g_bar, x - m + 1) && !Active(g_bar, x - m - 2), "side margin");
    Tick(IDC_PAUSED, true); Pump(300); Check(Active(g_bar, 5), "paused: the whole taskbar");
    Tick(IDC_PAUSED, false); Pump(300); Check(!Active(g_bar, 5), "resumed");
    Tick(IDC_TRIM, false); Pump(300); Check(Active(g_bar, 5), "off again: the whole taskbar");
}
static void Rest(DWORD original) {
    puts("general");
    Strip(0, 0, 0); Until(White, "starting from white icons"); Pump(500);
    g_notices = 0;
    Strip(255, 255, 255); Until(Black, "with notices to other apps"); Pump(300);
    Check(g_notices > 0, "this window got the notice");
    Tick(IDC_BROADCAST, false); Strip(0, 0, 0); Until(White, "without notices to other apps"); Pump(2000);   // the last broadcast may still be on its way
    g_notices = 0;
    Strip(255, 255, 255); Until(Black, "again without notices"); Pump(300);
    Check(g_notices == 0, "this window got nothing");
    Tick(IDC_BROADCAST, true);
    Tick(IDC_PAUSED, true); Strip(0, 0, 0); Pump(1500);
    Check(Theme() == original && Painted(), "paused: original theme and background");
    Tick(IDC_PAUSED, false); Strip(255, 255, 255); Until(SeeThrough, "resumed");
    Check(TrayIconThere(), "the icon is there");
    Tick(IDC_TRAY, false); Pump(300); Check(!TrayIconThere(), "the icon is hidden");
    SendMessageW(g_dlg, WM_CLOSE, 0, 0); Pump(500);
    CloseHandle(Run(L"")); Pump(1500);
    g_dlg = FindWindowW(kSettingsClass, nullptr);
    Check(g_dlg, "running the app again opens the settings");
    Tick(IDC_TRAY, true); Pump(300); Check(TrayIconThere(), "the icon is back");
}
static void Crash(DWORD original) {
    puts("crash");
    Tick(IDC_TRIM, true);
    Strip(original ? 0 : 255, original ? 0 : 255, original ? 0 : 255);
    Pump(2500);
    Check(!Active(g_bar, 5), "trimmed");
    DWORD pid = 0;
    GetWindowThreadProcessId(FindWindowW(APP, nullptr), &pid);
    const HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    TerminateProcess(p, 1); CloseHandle(p); Pump(1500);
    Check(Saved() == original && Theme() != original, "the original theme is still stored");
    Check(Active(g_bar, 5), "the DLL gives back the whole taskbar");
    RegWrite(kAppKey, L"Trim", 0);
    const HANDLE e = Run(L"--exit");
    WaitForSingleObject(e, 8000); CloseHandle(e); Pump(500);
    Check(Saved() == 9 && Theme() == original, "--exit restores it although nothing was running");
    Strip(0, 0, 0); Pump(500); Check(Painted(), "Windows paints the background again");
    CloseHandle(Run(L"")); Pump(1500);
    Strip(255, 255, 255); Until(SeeThrough, "opened again");
}

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const DWORD original = Saved();
    if (argc < 2 || original == 9) { puts("usage: scenario.exe path\\to\\TaskbarChameleon.exe, with the app open"); return 1; }
    g_exe = argv[1];
    const wchar_t backup[] = L"Software\\" APP L".TestBackup";
    HKEY from, to;
    RegOpenKeyExW(HKEY_CURRENT_USER, kAppKey, 0, KEY_READ, &from);
    RegCreateKeyExW(HKEY_CURRENT_USER, backup, 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &to, nullptr);
    RegCopyTreeW(from, nullptr, to);
    RegCloseKey(from); RegCloseKey(to);

    g_bar = FindWindowW(L"Shell_TrayWnd", nullptr);
    GetWindowRect(g_bar, &g_rc);
    g_bottom = GetSystemMetrics(SM_CYSCREEN);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = StripProc; wc.lpszClassName = L"tc_strip";
    RegisterClassW(&wc);
    g_strip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP,
                              g_rc.left, g_bottom - 200, g_rc.right - g_rc.left, 200, nullptr, nullptr, nullptr, nullptr);
    Idle();
    const HWND before = GetForegroundWindow();
    CloseHandle(Run(L"")); Pump(1500);
    g_dlg = FindWindowW(kSettingsClass, nullptr);
    Check(g_dlg, "settings window open");
    Tick(IDC_TRIM, false);                // the empty end of the taskbar is where the colours are read
    // Rules need a known active app: this one. The Alt key is what makes Windows accept the change.
    const HWND front = CreateWindowExW(WS_EX_TOOLWINDOW, L"Static", L"", WS_POPUP | WS_VISIBLE, 0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr);
    INPUT alt[2] = {};
    alt[0].type = alt[1].type = INPUT_KEYBOARD; alt[0].ki.wVk = alt[1].ki.wVk = VK_MENU; alt[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, alt, sizeof *alt); SetForegroundWindow(front); Pump(300);
    Check(GetForegroundWindow() == front, "this program is the active one");
    wchar_t app[MAX_PATH];
    ExeName(front, app);

    Colours(); Sensitivity(); Styles(); Rules(app); ActiveArea(); Rest(original); Crash(original);

    if ((g_dlg = FindWindowW(kSettingsClass, nullptr))) SendMessageW(g_dlg, WM_CLOSE, 0, 0);
    const HANDLE e = Run(L"--exit");
    WaitForSingleObject(e, 8000); CloseHandle(e);
    puts("close");
    Check(Theme() == original && Saved() == 9, "theme restored");
    RegDeleteTreeW(HKEY_CURRENT_USER, kAppKey);
    RegOpenKeyExW(HKEY_CURRENT_USER, backup, 0, KEY_READ, &from);
    RegCreateKeyExW(HKEY_CURRENT_USER, kAppKey, 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &to, nullptr);
    RegCopyTreeW(from, nullptr, to);
    RegDeleteValueW(to, L"OriginalSystemUsesLightTheme");
    RegCloseKey(from); RegCloseKey(to);
    RegDeleteTreeW(HKEY_CURRENT_USER, backup);
    DestroyWindow(g_strip);
    CloseHandle(Run(L""));                // leave it as it was: open
    SetForegroundWindow(before);
    printf("failures=%d END\n", g_bad);
    return g_bad;
}
