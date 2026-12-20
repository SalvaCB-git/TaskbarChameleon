// TaskbarChameleon resident: transparent taskbar whose icons contrast with what is behind it.
// One thread and no polling loop: it sleeps in GetMessage until a WinEvent arrives.
#include "common.h"
#include "resource.h"
#include <shellapi.h>
#include <stdarg.h>
#include <initializer_list>

constexpr UINT kMaxWaitMs = 1000;         // limit when events never stop arriving
constexpr UINT kWatchMs   = 1000;         // scroll watch: only with the taskbar in view and recent input

constexpr wchar_t kMutex[]    = L"Local\\" APP;
constexpr wchar_t kThemeKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
constexpr wchar_t kThemeVal[] = L"SystemUsesLightTheme";
constexpr wchar_t kOrigVal[]  = L"OriginalSystemUsesLightTheme";   // present only while running, or after a crash

enum : UINT_PTR { TM_SETTLE = 1, TM_CONFIRM, TM_WATCH, TM_RESCAN };
enum : UINT { WM_TRAYICON = WM_APP + 1 };

struct Bar {
    HWND hwnd; bool shown;
    RECT active = {-1, 0, 0, 0};          // what TrimBars applied: start of the icons, start of the tray, width, height
};

static HWND   g_wnd;
static Bar    g_bars[8];                  // [0] is always the primary one
static int    g_barCount;
static HWND   g_active;                   // taskbar whose background decides
static HWND   g_fg;                       // hooked foreground window
static HWND   g_app;                      // last foreground window that is not part of the taskbar: app rules
static HWINEVENTHOOK g_fgHook, g_trayHooks[2];
static Settings g_set;
static DWORD  g_original, g_theme;        // the user's value / the value applied
static DWORD  g_firstEvent, g_lastInput;
static UINT   g_taskbarCreated;
static bool   g_shown;                    // some taskbar is in view; otherwise there is no work
static bool   g_busy, g_restored;
static bool   g_styled;                   // the window accent is ours and must be given back
static HANDLE g_injector;                 // last injector started
static bool   g_told;                     // other apps were told about a theme that is not the user's
static HANDLE g_log;

static void Log(const char* fmt, ...) {
    if (!g_log) return;
    char buf[1100];                       // wvsprintf writes up to 1024
    int n = wsprintfA(buf, "%lu  ", GetTickCount());
    va_list ap; va_start(ap, fmt);
    n += wvsprintfA(buf + n, fmt, ap);
    va_end(ap);
    buf[n++] = '\r'; buf[n++] = '\n';
    DWORD w; WriteFile(g_log, buf, n, &w, nullptr);
}

// Full path of a file next to this program, or false if it does not fit.
static bool Sibling(wchar_t (&path)[MAX_PATH], const wchar_t* file) {
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    while (n && path[n - 1] != L'\\') n--;
    if (!n || n + lstrlenW(file) >= MAX_PATH) return false;
    lstrcpyW(path + n, file);
    return true;
}
static HANDLE Launch(const wchar_t* file, const wchar_t* args) {
    wchar_t exe[MAX_PATH], cmd[MAX_PATH + 16];
    if (!Sibling(exe, file)) return nullptr;
    wsprintfW(cmd, L"\"%s\"%s", exe, args);
    STARTUPINFOW si = {}; si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}
static void OpenSettings() {
    if (HANDLE p = Launch(APP L".Settings.exe", L"")) CloseHandle(p);
}

// ---------------------------------------------------------------- Taskbar style
static int MonitorBottom(const RECT& r) { // of the monitor that holds a taskbar, folded or not
    MONITORINFO mi = {}; mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromPoint({(r.left + r.right) / 2, r.top}, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcMonitor.bottom;
}
static RECT TrayArea(HWND bar, const RECT& r) {              // clock and notification icons
    RECT t = r;
    if (const HWND tray = FindWindowExW(bar, nullptr, L"TrayNotifyWnd", nullptr)) GetWindowRect(tray, &t);
    else t.left = r.right - MulDiv(240, GetDpiForWindow(bar), 96);   // room for a long date format
    return t;
}

static bool Styled() { return g_set.style != STYLE_UNTOUCHED && !g_set.paused && !g_restored; }

static void SetAccent(HWND bar) {
    struct Policy { int state, flags; DWORD color; int animation; };
    struct Data { int attribute; void* data; SIZE_T size; };
    using Fn = BOOL(WINAPI*)(HWND, Data*);
    static const Fn fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute")));
    const DWORD color = g_set.style == STYLE_TINT ? (g_set.opacity * 255 / 100) << 24 | g_set.tint : 0;   // AABBGGRR
    Policy p = {2 /*ACCENT_ENABLE_TRANSPARENTGRADIENT*/, 2, color, 0};
    Data d = {19 /*WCA_ACCENT_POLICY*/, &p, sizeof p};
    if (fn) fn(bar, &d);
}
static void ApplyStyle() {
    if (Styled()) {
        g_styled = true;
        for (int i = 0; i < g_barCount; i++) SetAccent(g_bars[i].hwnd);
    } else if (g_styled) {                // Explorer paints its own accent again
        g_styled = false;
        DWORD_PTR ignored;
        for (int i = 0; i < g_barCount; i++)
            SendMessageTimeoutW(g_bars[i].hwnd, WM_DWMCOMPOSITIONCHANGED, 1, 0, SMTO_ABORTIFHUNG, 200, &ignored);
    }
}

static bool TapLoaded() {
    const HANDLE tap = OpenMutexW(SYNCHRONIZE, FALSE, kTapMutex);
    if (tap) CloseHandle(tap);
    return tap;
}
// Tells the DLL whether to hide the background, and loads it the first time that is needed. The XAML
// diagnostics API drags in Windows.UI.Xaml.dll (tens of MB), so a short-lived child process calls it.
static void SyncTap() {
    SetWindowLongPtrW(g_wnd, GWLP_USERDATA, Styled());       // before looking for the DLL: it reads this as it starts
    if (TapLoaded()) {                    // already inside: reuse it, never repeat
        if (HANDLE wake = OpenEventW(EVENT_MODIFY_STATE, FALSE, kTapWake)) { SetEvent(wake); CloseHandle(wake); }
        Log("DLL reused, hide=%d", Styled());
        return;
    }
    if (!Styled() || !g_barCount) return; // no taskbar yet: TaskbarCreated will call again
    if (g_injector) {                     // it is still trying
        if (WaitForSingleObject(g_injector, 0) == WAIT_TIMEOUT) return;
        CloseHandle(g_injector); g_injector = nullptr;
    }
    static DWORD last;
    static int recent;
    const DWORD now = GetTickCount();
    if (now - last > 60000) recent = 0;
    last = now;
    if (++recent > 2) { Log("Explorer keeps restarting: no more injections"); return; }
    g_injector = Launch(APP L".exe", L" --inject");
    Log("injector started: %d", g_injector != nullptr);
}
static int RunInjector() {
    wchar_t dll[MAX_PATH];
    if (!Sibling(dll, APP L".Tap-" WIDEN(VERSION) L".dll")) return 2;
    if (GetFileAttributesW(dll) == INVALID_FILE_ATTRIBUTES) return 3;

    using Fn = HRESULT(WINAPI*)(PCWSTR, DWORD, PCWSTR, PCWSTR, CLSID, PCWSTR);
    HMODULE xaml = LoadLibraryExW(L"Windows.UI.Xaml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto init = xaml ? reinterpret_cast<Fn>(reinterpret_cast<void*>(
        GetProcAddress(xaml, "InitializeXamlDiagnosticsEx"))) : nullptr;
    if (!init) return 4;

    HRESULT hr = E_FAIL;
    for (int attempt = 0; attempt < 20; attempt++) {          // Explorer may take a while at sign-in
        if (GetWindowLongPtrW(FindWindowW(APP, nullptr), GWLP_USERDATA) != 1) return 5;   // no longer wanted
        DWORD pid = 0;
        if (HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr)) GetWindowThreadProcessId(bar, &pid);
        for (int i = 1; pid && i <= 16; i++) {                // another tool may hold an endpoint
            wchar_t endpoint[40];
            wsprintfW(endpoint, L"VisualDiagConnection%d", i);
            hr = init(endpoint, pid, nullptr, dll, kTapClsid, nullptr);
            if (SUCCEEDED(hr)) return 0;
            if (hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) break;
        }
        Sleep(500);
    }
    return hr;
}

// ---------------------------------------------------------------- Active area
static int IconsHalf(HWND bar) {           // from the center of the taskbar to the start of its icons, at 96 dpi; 0 if not known
    RECT r, s;
    const HWND start = FindWindowExW(bar, nullptr, L"Start", nullptr);
    if (!start || !GetWindowRect(start, &s) || !GetWindowRect(bar, &r) || s.left <= r.left) return 0;
    return MulDiv((r.left + r.right) / 2 - s.left, 96, GetDpiForWindow(bar)) + 1;
}
static bool SameIcons() {                  // every taskbar shows the same buttons, without labels: the defaults of Windows
    DWORD changed = 0;
    for (const wchar_t* val : {L"MMTaskbarMode", L"TaskbarGlomLevel", L"MMTaskbarGlomLevel"})
        changed |= RegRead(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", val, 0);
    return !changed;
}
// A window region: outside it, clicks reach the window behind. Only while fully unfolded: the whole edge must unfold
// the taskbar, and Explorer sets regions of its own while it slides next to another monitor, and removes ours.
static void TrimBars() {
    for (int i = 0; i < g_barCount; i++) {
        Bar& b = g_bars[i];
        RECT r, want = {};                // empty: the whole taskbar
        GetWindowRect(b.hwnd, &r);
        if (g_set.trim && r.bottom <= MonitorBottom(r) && !g_set.paused && !g_restored) {
            int half = IconsHalf(b.hwnd);
            // Explorer often says that the icons of a secondary taskbar start at 0.
            if (!half && SameIcons()) half = IconsHalf(g_bars[0].hwnd);
            const int dpi = GetDpiForWindow(b.hwnd), w = r.right - r.left, m = MulDiv(g_set.margin, dpi, 96),
                      left = half ? w / 2 - MulDiv(half, dpi, 96) - m : 0;
            // shortcut: the windows of Explorer give a wrong end for the icons, so it is mirrored from their start:
            // only right when they are centered. Left-aligned icons keep the whole taskbar until the DLL measures them.
            if (left > 0 && left < w / 2) want = {left, TrayArea(b.hwnd, r).left - r.left - m, w, r.bottom - r.top};
        }
        if (EqualRect(&want, &b.active) || IsHungAppWindow(b.hwnd)) continue;    // SetWindowRgn waits for its thread
        b.active = want;
        HRGN rgn = nullptr;
        if (!want.left) {
            RECT box;                     // only ours starts after the left end: leave the one of Explorer alone
            if (GetWindowRgnBox(b.hwnd, &box) == ERROR || box.left <= 0) continue;
        } else {
            rgn = CreateRectRgn(want.left, 0, want.right - want.left, want.bottom);
            const HRGN tray = CreateRectRgn(want.top, 0, want.right, want.bottom);
            CombineRgn(rgn, rgn, tray, RGN_OR);
            DeleteObject(tray);
        }
        SetWindowRgn(b.hwnd, rgn, TRUE);  // Windows owns the region from here on
        Log("active area %d: %ld-%ld and from %ld", i, want.left, want.right - want.left, want.top);
    }
}

// ---------------------------------------------------------------- Taskbars
static bool IsShown(HWND bar) {           // false while auto-hide keeps it folded
    RECT r; GetWindowRect(bar, &r);
    return r.top < MonitorBottom(r) - 4 && IsWindowVisible(bar);
}
static Bar* FindBar(HWND h) {
    for (int i = 0; i < g_barCount; i++) if (g_bars[i].hwnd == h) return &g_bars[i];
    return nullptr;
}
static void PickActive() {                // if the active taskbar is not in view, another one that is
    const Bar* a = FindBar(g_active);
    if (a && a->shown) return;
    g_active = g_bars[0].hwnd;
    for (int i = 0; i < g_barCount; i++)
        if (g_bars[i].shown) { g_active = g_bars[i].hwnd; return; }
}
static void HookForeground();
static void UpdateWatch() {               // with every taskbar hidden, no timer is left running
    g_shown = false;
    for (int i = 0; i < g_barCount; i++) g_shown |= g_bars[i].shown;
    if (g_shown && !g_set.paused) SetCoalescableTimer(g_wnd, TM_WATCH, kWatchMs, nullptr, 500);
    else {
        for (UINT_PTR t : {TM_WATCH, TM_SETTLE, TM_CONFIRM}) KillTimer(g_wnd, t);
        g_firstEvent = 0;
    }
    HookForeground();
}
static void CALLBACK OnWinEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);

static void AttachBars() {
    for (auto& h : g_trayHooks) if (h) { UnhookWinEvent(h); h = nullptr; }
    g_barCount = 0;
    if (HWND h = FindWindowW(L"Shell_TrayWnd", nullptr)) {
        g_bars[g_barCount++] = Bar{h, IsShown(h)};
        DWORD pid, tid = GetWindowThreadProcessId(h, &pid);
        const DWORD ev[] = {EVENT_OBJECT_SHOW, EVENT_OBJECT_LOCATIONCHANGE};
        for (int i = 0; i < 2; i++)       // only the taskbar's thread: no noise from the mouse or other apps
            g_trayHooks[i] = SetWinEventHook(ev[i], ev[i], nullptr, OnWinEvent, pid, tid, WINEVENT_OUTOFCONTEXT);
    }
    for (HWND h = nullptr; g_barCount && g_barCount < 8 &&
         (h = FindWindowExW(nullptr, h, L"Shell_SecondaryTrayWnd", nullptr));)
        g_bars[g_barCount++] = Bar{h, IsShown(h)};
    PickActive();
    ApplyStyle();
    TrimBars();
    UpdateWatch();
    Log("taskbars=%d shown=%d", g_barCount, g_barCount && g_bars[0].shown);
}

// ---------------------------------------------------------------- Sampling
// One read of the tray area at its resting position. Only the two top and the two bottom rows count: there
// are no icons there and, with our style, the real background shows through. A taskbar that Windows paints
// would only show its own colour, so then the four rows right above it are read instead.
static int SampleLuma() {
    if (!g_active || !IsWindow(g_active)) return -1;
    RECT r; GetWindowRect(g_active, &r);
    int h = r.bottom - r.top, y = MonitorBottom(r) - h;
    const RECT t = TrayArea(g_active, r);
    const int w = t.right - t.left;
    if (w <= 0 || w > 2000 || h < 8 || h > 400) return -1;
    if (!Styled() || !TapLoaded()) { h = 4; y -= h; }

    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    int luma = -1;
    if (bmp) {
        HGDIOBJ old = SelectObject(dc, bmp);
        if (BitBlt(dc, 0, 0, w, h, screen, t.left, y, SRCCOPY)) {
            GdiFlush();
            const int rows[] = {0, 1, h - 2, h - 1};
            unsigned sum = 0, count = 0;
            for (int row : rows) {
                const BYTE* p = static_cast<const BYTE*>(bits) + row * w * 4;
                for (int x = 0; x < w; x += 4, count++)      // Rec. 709 in integers: the weights add up to 256
                    sum += (54u * p[x * 4 + 2] + 183u * p[x * 4 + 1] + 19u * p[x * 4]) >> 8;
            }
            luma = static_cast<int>(sum / count);
        }
        SelectObject(dc, old);
        DeleteObject(bmp);
    }
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return luma;
}

// ---------------------------------------------------------------- Notification icon
static void TrayIcon(DWORD op) {          // NIM_MODIFY gives it the colour of the theme and the size of the taskbar's DPI
    static bool there;
    if (op != NIM_ADD && !there) return;
    there = op != NIM_DELETE;
    const int size = GetSystemMetricsForDpi(SM_CXSMICON, g_barCount ? GetDpiForWindow(g_bars[0].hwnd) : 96);
    const HICON icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_TRAY + (g_theme ? 1 : 0)),
                                                     IMAGE_ICON, size, size, 0));
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof nid; nid.hWnd = g_wnd; nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON; nid.hIcon = icon;
    lstrcpyW(nid.szTip, APP);
    // shell32 takes a third of our memory and is needed for an instant: do not keep it.
    const HMODULE shell = LoadLibraryExW(L"shell32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    using Fn = BOOL(WINAPI*)(DWORD, PNOTIFYICONDATAW);
    if (const Fn fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(shell, "Shell_NotifyIconW")))) fn(op, &nid);
    FreeLibrary(shell);
    DestroyIcon(icon);                    // the taskbar keeps its own copy
    Log("icon op=%lu size=%d %s", op, size, g_theme ? "black" : "white");
}

// ---------------------------------------------------------------- Icon colour
static void ApplyTheme(DWORD light) {
    g_theme = light;
    RegWrite(kThemeKey, kThemeVal, light);
    // Directed notice: only Explorer reads the theme again and the icons change at once.
    const LPARAM what = reinterpret_cast<LPARAM>(L"ImmersiveColorSet");
    DWORD_PTR ignored;
    for (int i = 0; i < g_barCount; i++)
        SendMessageTimeoutW(g_bars[i].hwnd, WM_SETTINGCHANGE, 0, what, SMTO_ABORTIFHUNG, 200, &ignored);
    TrayIcon(NIM_MODIFY);
    ApplyStyle();                         // Explorer may reset the accent when the theme changes
    if (g_set.broadcast || (g_told && light == g_original)) {
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, what, SMTO_ABORTIFHUNG, 100, &ignored);
        g_told = light != g_original;
    }
}

static DWORD ActiveRule() {
    wchar_t exe[MAX_PATH];
    if (!g_app || !ExeName(g_app, exe)) return RULE_NONE;
    const DWORD rule = RegRead(kRulesKey, exe, RULE_NONE);
    Log("active app=%ls rule=%lu", exe, rule);
    return rule;
}

static void Evaluate(bool confirmed) {
    if (g_busy || g_set.paused || !g_shown) return;
    g_busy = true;
    LASTINPUTINFO li = {sizeof li, 0};
    GetLastInputInfo(&li);
    g_lastInput = li.dwTime;
    KillTimer(g_wnd, TM_CONFIRM);
    const DWORD rule = ActiveRule();
    int luma = -1;                        // -1: no reading, nothing changes
    if (rule == RULE_WHITE || rule == RULE_BLACK) { luma = rule == RULE_BLACK ? 255 : 0; confirmed = true; }
    else if (rule != RULE_KEEP) luma = SampleLuma();
    DWORD want = g_theme;
    if (luma >= static_cast<int>(g_set.blackAt)) want = 1;
    else if (luma >= 0 && luma <= static_cast<int>(g_set.whiteAt)) want = 0;
    Log("luma=%d icons=%s%s", luma, want ? "black" : "white",
        want == g_theme ? "" : confirmed ? " CHANGE" : " (to confirm)");
    if (want != g_theme) {
        if (confirmed) ApplyTheme(want);
        else SetTimer(g_wnd, TM_CONFIRM, g_set.delay / 2, nullptr);
    }
    g_busy = false;
}

static void Schedule() {                  // debounce with an upper limit
    if (!g_shown) return;
    const DWORD now = GetTickCount();
    if (!g_firstEvent) g_firstEvent = now ? now : 1;
    else if (now - g_firstEvent > kMaxWaitMs) return;
    SetTimer(g_wnd, TM_SETTLE, g_set.delay, nullptr);
}

// ---------------------------------------------------------------- Events
static void HookForeground() {            // with the taskbars hidden, no window is listened to
    HWND fg = g_shown ? GetForegroundWindow() : nullptr;
    if (fg == g_fg) return;
    g_fg = fg;
    if (g_fgHook) { UnhookWinEvent(g_fgHook); g_fgHook = nullptr; }
    DWORD pid = 0, tid = fg ? GetWindowThreadProcessId(fg, &pid) : 0;
    if (tid && pid != GetCurrentProcessId())                 // position and title (browser tab changed)
        g_fgHook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_NAMECHANGE, nullptr,
                                   OnWinEvent, pid, tid, WINEVENT_OUTOFCONTEXT);
}

// Using the taskbar, its flyouts or Alt+Tab must not end the rule of the app behind them: of the windows of the
// taskbar's own process, only folders and the desktop count as an app.
static void NoteApp(HWND h) {
    wchar_t cls[40];
    if (!h || !GetClassNameW(h, cls, 40)) return;
    DWORD pid = 0, shell = 0;
    GetWindowThreadProcessId(h, &pid);
    if (g_barCount) GetWindowThreadProcessId(g_bars[0].hwnd, &shell);
    const bool app = pid != shell || !lstrcmpW(cls, L"CabinetWClass") || !lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW");
    Log("foreground: %ls%s", cls, app ? "" : " (taskbar)");
    if (app) g_app = h;
}

static void CALLBACK OnWinEvent(HWINEVENTHOOK, DWORD ev, HWND hwnd, LONG obj, LONG child, DWORD, DWORD) {
    if (ev == EVENT_SYSTEM_FOREGROUND) { NoteApp(hwnd); HookForeground(); Schedule(); return; }
    if (ev < EVENT_OBJECT_CREATE) { Schedule(); return; }    // end of move, minimize or restore
    if (obj != OBJID_WINDOW || child != CHILDID_SELF) return;

    if (Bar* b = FindBar(hwnd)) {
        if (g_set.trim) TrimBars();
        const bool shown = IsShown(hwnd);
        if (shown == b->shown) return;
        b->shown = shown;
        if (shown) g_active = hwnd;
        else PickActive();
        UpdateWatch();
        Log("taskbar %s", shown ? "unfolding" : "hidden");
        if (shown) { ApplyStyle(); Evaluate(true); }         // still sliding: fix it now, no debounce
        Schedule();
    } else if (ev == EVENT_OBJECT_SHOW) {                    // new taskbar on another monitor
        wchar_t cls[32];
        if (GetClassNameW(hwnd, cls, 32) && !lstrcmpW(cls, L"Shell_SecondaryTrayWnd"))
            SetTimer(g_wnd, TM_RESCAN, 1000, nullptr);
    } else if (hwnd == g_fg) Schedule();
    else if (g_set.trim && FindBar(GetAncestor(hwnd, GA_PARENT))) TrimBars();     // an app opened or closed: the icons moved
}

// ---------------------------------------------------------------- Menu of the notification icon
static void TrayMenu() {
    HMENU m = CreatePopupMenu();
    for (UINT id : {IDS_MENU_SETTINGS, IDS_MENU_PAUSE, IDS_MENU_EXIT}) {
        wchar_t text[64];
        LoadStringW(nullptr, id, text, 64);
        AppendMenuW(m, id == IDS_MENU_PAUSE && g_set.paused ? MF_CHECKED : 0, id, text);
    }
    POINT p; GetCursorPos(&p);
    SetForegroundWindow(g_wnd);
    const UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY, p.x, p.y, 0, g_wnd, nullptr);
    DestroyMenu(m);
    if (cmd == IDS_MENU_SETTINGS) OpenSettings();
    else if (cmd == IDS_MENU_PAUSE) {
        RegWrite(kAppKey, L"Paused", !g_set.paused);
        PostMessageW(g_wnd, WM_RELOAD, 0, 0);
    } else if (cmd == IDS_MENU_EXIT) DestroyWindow(g_wnd);
}

// ---------------------------------------------------------------- Life cycle
static void Reload() {                    // the settings window or the menu wrote the registry
    const Settings old = g_set;
    const bool styled = Styled();
    g_set.Load();
    Log("settings: style=%lu black=%lu white=%lu delay=%lu paused=%lu", g_set.style, g_set.blackAt, g_set.whiteAt,
        g_set.delay, g_set.paused);
    if (g_set.paused && g_theme != g_original) ApplyTheme(g_original);
    else if (g_set.broadcast && !old.broadcast) ApplyTheme(g_theme);      // other apps catch up
    else ApplyStyle();
    if (Styled() != styled) SyncTap();
    TrimBars();
    if (g_set.tray != old.tray) TrayIcon(g_set.tray ? NIM_ADD : NIM_DELETE);
    UpdateWatch();
    Schedule();
}
static void Restore(bool sessionEnding) {
    if (g_restored) return;
    g_restored = true;
    if (sessionEnding) RegWrite(kThemeKey, kThemeVal, g_original);   // Explorer is closing: the registry is enough
    else if (g_theme != g_original) ApplyTheme(g_original);          // the DLL undoes its part by itself
    else ApplyStyle();
    if (!sessionEnding) TrimBars();
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kAppKey, kOrigVal);
    Log("restored SystemUsesLightTheme=%lu", g_original);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER:
        if (wp == TM_WATCH) {             // without new input there is no scroll to watch
            LASTINPUTINFO li = {sizeof li, 0};
            if (GetLastInputInfo(&li) && li.dwTime != g_lastInput) Evaluate(false);
            return 0;
        }
        KillTimer(h, wp);
        if (wp == TM_SETTLE) { g_firstEvent = 0; Evaluate(false); }
        else if (wp == TM_CONFIRM) Evaluate(true);
        else if (wp == TM_RESCAN) { AttachBars(); TrayIcon(NIM_MODIFY); Schedule(); }
        return 0;
    case WM_SETTINGCHANGE:
        if (lp && !lstrcmpW(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet")) {
            const DWORD now = RegRead(kThemeKey, kThemeVal, g_theme);
            if (now != g_theme) {         // the user changed it: that is the new original value
                g_theme = g_original = now;
                RegWrite(kAppKey, kOrigVal, now);
                TrayIcon(NIM_MODIFY);
            }
            ApplyStyle();
            Schedule();
        }
        return 0;
    case WM_DISPLAYCHANGE:                // resolution, DPI or monitors
    case WM_DPICHANGED:
        SetTimer(h, TM_RESCAN, 1000, nullptr);
        return 0;
    case WM_TRAYICON:
        if (LOWORD(lp) == WM_LBUTTONUP) OpenSettings();
        else if (LOWORD(lp) == WM_RBUTTONUP) TrayMenu();
        return 0;
    case WM_RELOAD:
        Reload();
        return 0;
    case WM_QUERYENDSESSION:
        return TRUE;
    case WM_ENDSESSION:
        if (wp) Restore(true);
        return 0;
    case WM_DESTROY:
        TrayIcon(NIM_DELETE);
        Restore(false);
        PostQuitMessage(0);
        return 0;
    }
    if (msg == g_taskbarCreated && msg) { // Explorer has started or restarted
        Log("TaskbarCreated");
        AttachBars();
        if (g_injector) { CloseHandle(g_injector); g_injector = nullptr; }   // it may be about to give up: start another
        SyncTap();
        if (g_set.tray) TrayIcon(NIM_ADD);
        Schedule();
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);    // WM_CLOSE ends up in WM_DESTROY
}

static BOOL WINAPI OnConsole(DWORD) {     // Ctrl+C or closing the --debug console
    HANDLE self = OpenMutexW(SYNCHRONIZE, FALSE, kMutex);
    PostMessageW(g_wnd, WM_CLOSE, 0, 0);
    if (self) WaitForSingleObject(self, 3000);
    return TRUE;
}
static void OpenLog() {
    g_log = GetStdHandle(STD_OUTPUT_HANDLE);
    const DWORD type = g_log ? GetFileType(g_log) : FILE_TYPE_UNKNOWN;
    if (type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE) return;   // output redirected to a file
    AllocConsole();
    g_log = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    SetConsoleCtrlHandler(OnConsole, TRUE);
}

static bool CloseAndWait(const wchar_t* cls) {               // false if it is still running
    const HWND w = FindWindowW(cls, nullptr);
    if (!w) return true;
    DWORD pid; GetWindowThreadProcessId(w, &pid);
    const HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
    PostMessageW(w, WM_CLOSE, 0, 0);
    if (!p) return true;
    const bool closed = WaitForSingleObject(p, 5000) == WAIT_OBJECT_0;
    CloseHandle(p);
    return closed;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR args, int) {
    if (wcsstr(args, L"--inject")) return RunInjector();
    const bool exiting = wcsstr(args, L"--exit");
    if (exiting) {                        // used by the uninstaller
        if (!CloseAndWait(kSettingsClass) || !CloseAndWait(APP)) return 1;
        if (RegRead(kAppKey, kOrigVal, 2) == 2) return 0;    // otherwise it crashed: go on just to restore
    } else if (FindWindowW(APP, nullptr)) { OpenSettings(); return 0; }
    HANDLE mutex = CreateMutexW(nullptr, FALSE, kMutex);
    if (WaitForSingleObject(mutex, 3000) == WAIT_TIMEOUT) return 1;   // the previous one may be closing

    if (wcsstr(args, L"--debug")) OpenLog();
    g_set.Load();
    if (exiting) { g_set.paused = 1; g_set.tray = 0; g_styled = g_told = true; }

    // If the previous run died without cleaning up, the original value is still stored.
    g_theme    = RegRead(kThemeKey, kThemeVal, 1);
    g_original = RegRead(kAppKey, kOrigVal, g_theme);
    RegWrite(kAppKey, kOrigVal, g_original);

    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = APP;
    RegisterClassW(&wc);
    // Top-level window that is never shown: an HWND_MESSAGE one would not receive TaskbarCreated.
    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW, APP, APP, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    if (!g_wnd) return 1;

    const DWORD ranges[][2] = {{EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
                               {EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND},
                               {EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND}};
    for (auto& r : ranges)
        SetWinEventHook(r[0], r[1], nullptr, OnWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    Log("start theme=%lu original=%lu", g_theme, g_original);
    AttachBars();
    if (g_set.paused && g_theme != g_original) ApplyTheme(g_original);
    NoteApp(GetForegroundWindow());
    SyncTap();
    if (g_set.tray) TrayIcon(NIM_ADD);
    Schedule();
    if (exiting) PostMessageW(g_wnd, WM_CLOSE, 0, 0);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
    ReleaseMutex(mutex);
    return 0;
}
