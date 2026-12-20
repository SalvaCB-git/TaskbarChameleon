// TaskbarChameleon settings window: writes the registry and tells the resident to read it again.
// It is a separate program so that none of this stays in memory once the window is closed.
#include "common.h"
#include "resource.h"
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <initializer_list>

constexpr wchar_t kRunKey[]      = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kApprovedKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr wchar_t kThemeKey[]    = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
constexpr COLORREF kDarkBack = RGB(32, 32, 32), kDarkField = RGB(43, 43, 43), kDarkText = RGB(255, 255, 255);

static HWND     g_dlg;
static Settings g_set;
static bool     g_dark;
static HBRUSH   g_back, g_field, g_swatch;
static HFONT    g_bold;

static HWND Item(int id) { return GetDlgItem(g_dlg, id); }
static void Save(const wchar_t* val, DWORD v) {
    RegWrite(kAppKey, val, v);
    PostMessageW(FindWindowW(APP, nullptr), WM_RELOAD, 0, 0);
}

// ---------------------------------------------------------------- Start with Windows
static bool RunCommand(wchar_t (&cmd)[MAX_PATH + 2]) {       // "C:\...\TaskbarChameleon.exe", next to this program
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    while (n && path[n - 1] != L'\\') n--;
    path[n] = 0;
    if (!n || n + lstrlenW(APP L".exe") >= MAX_PATH) return false;
    wsprintfW(cmd, L"\"%s" APP L".exe\"", path);
    return true;
}
static bool AutostartOn() {
    wchar_t want[MAX_PATH + 2], have[MAX_PATH + 2];
    DWORD cb = sizeof have;
    if (!RunCommand(want) || RegGetValueW(HKEY_CURRENT_USER, kRunKey, APP, RRF_RT_REG_SZ, nullptr, have, &cb)
        || lstrcmpiW(want, have)) return false;
    BYTE approved[12] = {};               // odd first byte: switched off in Task Manager or in Windows Settings
    cb = sizeof approved;
    RegGetValueW(HKEY_CURRENT_USER, kApprovedKey, APP, RRF_RT_REG_BINARY, nullptr, approved, &cb);
    return !(approved[0] & 1);
}
static void SetAutostart(bool on) {
    wchar_t cmd[MAX_PATH + 2];
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kApprovedKey, APP);
    if (!on) RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, APP);
    else if (RunCommand(cmd))
        RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, APP, REG_SZ, cmd, (lstrlenW(cmd) + 1) * sizeof *cmd);
}

// ---------------------------------------------------------------- Values -> controls
static void ShowSlider(int id, DWORD v) {
    wchar_t text[16];
    const bool luma = id == IDC_BLACKAT || id == IDC_WHITEAT;
    wsprintfW(text, id == IDC_DELAY ? L"%d ms" : id == IDC_MARGIN ? L"%d px" : L"%d %%", luma ? (v * 100 + 127) / 255 : v);
    SendDlgItemMessageW(g_dlg, id, TBM_SETPOS, TRUE, v);
    SetDlgItemTextW(g_dlg, id + IDC_VALUES, text);
}
static void ShowAll() {
    g_set.Load();
    CheckDlgButton(g_dlg, IDC_AUTOSTART, AutostartOn());
    CheckDlgButton(g_dlg, IDC_TRAY, g_set.tray);
    CheckDlgButton(g_dlg, IDC_BROADCAST, g_set.broadcast);
    CheckDlgButton(g_dlg, IDC_PAUSED, g_set.paused);
    CheckDlgButton(g_dlg, IDC_TRIM, g_set.trim);
    EnableWindow(Item(IDC_MARGIN), g_set.trim);
    SendDlgItemMessageW(g_dlg, IDC_STYLE, CB_SETCURSEL, g_set.style, 0);
    for (int id : {IDC_COLOR, IDC_OPACITY}) EnableWindow(Item(id), g_set.style == STYLE_TINT);
    if (g_swatch) DeleteObject(g_swatch);
    g_swatch = CreateSolidBrush(g_set.tint);
    InvalidateRect(Item(IDC_SWATCH), nullptr, TRUE);
    ShowSlider(IDC_OPACITY, g_set.opacity);
    ShowSlider(IDC_BLACKAT, g_set.blackAt);
    ShowSlider(IDC_WHITEAT, g_set.whiteAt);
    ShowSlider(IDC_DELAY, g_set.delay);
    ShowSlider(IDC_MARGIN, g_set.margin);
}

// ---------------------------------------------------------------- App rules
static void ShowRules(const wchar_t* select) {
    const HWND list = Item(IDC_RULES);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    HKEY key;
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, kRulesKey, 0, KEY_READ, &key)) {
        for (DWORD i = 0;; i++) {
            wchar_t exe[MAX_PATH], rule[64], line[MAX_PATH + 66];
            DWORD n = MAX_PATH, type, v = 0, cb = sizeof v;
            const LSTATUS e = RegEnumValueW(key, i, exe, &n, nullptr, &type, reinterpret_cast<BYTE*>(&v), &cb);
            if (e == ERROR_NO_MORE_ITEMS) break;
            if (e || type != REG_DWORD || v >= RULE_NONE) continue;
            LoadStringW(nullptr, IDS_RULE + v, rule, 64);
            wsprintfW(line, L"%s\t%s", exe, rule);
            const LRESULT at = SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line));
            SendMessageW(list, LB_SETITEMDATA, at, v);
        }
        RegCloseKey(key);
    }
    if (select) SendMessageW(list, LB_SELECTSTRING, -1, reinterpret_cast<LPARAM>(select));
    EnableWindow(Item(IDC_REMOVE), SendMessageW(list, LB_GETCURSEL, 0, 0) >= 0);
}
static bool SelectedRule(wchar_t (&exe)[MAX_PATH + 66], DWORD& rule) {
    const LRESULT at = SendDlgItemMessageW(g_dlg, IDC_RULES, LB_GETCURSEL, 0, 0);
    if (at < 0) return false;
    SendDlgItemMessageW(g_dlg, IDC_RULES, LB_GETTEXT, at, reinterpret_cast<LPARAM>(exe));
    rule = static_cast<DWORD>(SendDlgItemMessageW(g_dlg, IDC_RULES, LB_GETITEMDATA, at, 0));
    for (wchar_t* c = exe; *c; c++) if (*c == L'\t') { *c = 0; break; }
    return true;
}
static void AddRule() {
    wchar_t text[MAX_PATH];
    int n = static_cast<int>(GetDlgItemTextW(g_dlg, IDC_EXE, text, MAX_PATH - 4));
    while (n && (text[n - 1] == L' ' || text[n - 1] == L'"')) text[--n] = 0;
    wchar_t* name = text;                 // a full path is fine too: only the file name is kept
    for (wchar_t* c = text; *c; c++) if (*c == L'\\' || *c == L'/' || *c == L'"') name = c + 1;
    while (*name == L' ') name++;
    n = lstrlenW(name);
    if (!n) { MessageBeep(MB_ICONWARNING); SetFocus(Item(IDC_EXE)); return; }
    if (n < 4 || lstrcmpiW(name + n - 4, L".exe")) lstrcatW(name, L".exe");
    RegWrite(kRulesKey, name, static_cast<DWORD>(SendDlgItemMessageW(g_dlg, IDC_RULE, CB_GETCURSEL, 0, 0)));
    PostMessageW(FindWindowW(APP, nullptr), WM_RELOAD, 0, 0);
    ShowRules(name);
}
static void RemoveRule() {
    wchar_t exe[MAX_PATH + 66];
    DWORD rule;
    if (!SelectedRule(exe, rule)) return;
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kRulesKey, exe);
    PostMessageW(FindWindowW(APP, nullptr), WM_RELOAD, 0, 0);
    SetFocus(Item(IDC_RULES));            // the button is about to be disabled
    ShowRules(nullptr);
}
static BOOL CALLBACK ListApp(HWND w, LPARAM combo) {
    wchar_t exe[MAX_PATH];
    if (IsWindowVisible(w) && GetWindowTextLengthW(w) && !GetWindow(w, GW_OWNER) && ExeName(w, exe)
        && SendMessageW(reinterpret_cast<HWND>(combo), CB_FINDSTRINGEXACT, -1, reinterpret_cast<LPARAM>(exe)) < 0)
        SendMessageW(reinterpret_cast<HWND>(combo), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(exe));
    return TRUE;
}

// ---------------------------------------------------------------- Look
static void Fonts() {                     // the dialog manager scales the font; the headings need it in bold
    LOGFONTW f;
    GetObjectW(reinterpret_cast<HFONT>(SendMessageW(g_dlg, WM_GETFONT, 0, 0)), sizeof f, &f);
    f.lfWeight = FW_SEMIBOLD;
    const HFONT old = g_bold;
    g_bold = CreateFontIndirectW(&f);
    for (int id = IDC_HEADING; id < IDC_HEADING + 4; id++)
        SendDlgItemMessageW(g_dlg, id, WM_SETFONT, reinterpret_cast<WPARAM>(g_bold), TRUE);
    if (old) DeleteObject(old);
}
static bool WantDark() {
    HIGHCONTRASTW hc = {sizeof hc, 0, nullptr};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0);
    return !(hc.dwFlags & HCF_HIGHCONTRASTON) && !RegRead(kThemeKey, L"AppsUseLightTheme", 1);
}
static void Theme() {
    g_dark = WantDark();
    // Undocumented, like every dark mode for native controls: if an ordinal goes missing, they just stay light.
    const HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    if (auto mode = reinterpret_cast<int(WINAPI*)(int)>(reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(135)))))
        mode(1 /*AllowDark*/);
    const auto allow = reinterpret_cast<bool(WINAPI*)(HWND, bool)>(reinterpret_cast<void*>(
        GetProcAddress(ux, MAKEINTRESOURCEA(133))));
    const BOOL title = g_dark;
    DwmSetWindowAttribute(g_dlg, DWMWA_USE_IMMERSIVE_DARK_MODE, &title, sizeof title);
    for (HWND c = GetWindow(g_dlg, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        wchar_t cls[16];
        GetClassNameW(c, cls, 16);
        if (allow) allow(c, g_dark);
        SetWindowTheme(c, !g_dark ? nullptr : lstrcmpiW(cls, L"ComboBox") ? L"DarkMode_Explorer" : L"DarkMode_CFD", nullptr);
    }
    RedrawWindow(g_dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}
// The dark theme of a check box still writes its text in black.
static LRESULT DrawCheck(const NMCUSTOMDRAW* cd) {
    const HWND h = cd->hdr.hwndFrom;
    const int dpi = GetDpiForWindow(h);
    const HTHEME theme = OpenThemeData(h, L"Button");
    if (!theme) return CDRF_DODEFAULT;
    RECT r = cd->rc;
    FillRect(cd->hdc, &r, g_back);
    SIZE s = {};
    GetThemePartSize(theme, cd->hdc, BP_CHECKBOX, CBS_UNCHECKEDNORMAL, nullptr, TS_DRAW, &s);
    RECT box = {r.left, (r.top + r.bottom - s.cy) / 2, r.left + s.cx, 0};
    box.bottom = box.top + s.cy;
    const int state = cd->uItemState & CDIS_SELECTED ? 2 : cd->uItemState & CDIS_HOT ? 1 : 0;
    DrawThemeBackground(theme, cd->hdc, BP_CHECKBOX, state + (IsDlgButtonChecked(g_dlg, GetDlgCtrlID(h))
                        ? CBS_CHECKEDNORMAL : CBS_UNCHECKEDNORMAL), &box, nullptr);
    CloseThemeData(theme);
    wchar_t text[128];
    GetWindowTextW(h, text, 128);
    r.left = box.right + MulDiv(4, dpi, 96);
    SetBkMode(cd->hdc, TRANSPARENT);
    SetTextColor(cd->hdc, kDarkText);
    const LRESULT ui = SendMessageW(h, WM_QUERYUISTATE, 0, 0);
    DrawTextW(cd->hdc, text, -1, &r, DT_SINGLELINE | DT_VCENTER | (ui & UISF_HIDEACCEL ? DT_HIDEPREFIX : 0));
    if (GetFocus() == h && !(ui & UISF_HIDEFOCUS)) {
        SetBkColor(cd->hdc, kDarkBack);
        DrawTextW(cd->hdc, text, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_CALCRECT);
        OffsetRect(&r, 0, (cd->rc.bottom - cd->rc.top - (r.bottom - r.top)) / 2);
        InflateRect(&r, MulDiv(2, dpi, 96), 0);
        DrawFocusRect(cd->hdc, &r);
    }
    return CDRF_SKIPDEFAULT;
}
static void PickColor() {
    static COLORREF custom[16];
    CHOOSECOLORW cc = {};
    cc.lStructSize = sizeof cc; cc.hwndOwner = g_dlg;
    cc.rgbResult = g_set.tint; cc.lpCustColors = custom;
    cc.Flags = CC_RGBINIT | CC_FULLOPEN | CC_ANYCOLOR;
    if (ChooseColorW(&cc)) { Save(L"Tint", cc.rgbResult); ShowAll(); }
}

// ---------------------------------------------------------------- Dialog
static void OnSlider(int id) {
    const DWORD v = static_cast<DWORD>(SendDlgItemMessageW(g_dlg, id, TBM_GETPOS, 0, 0));
    if (id == IDC_OPACITY) Save(L"Opacity", v);
    else if (id == IDC_DELAY) Save(L"DelayMs", v);
    else if (id == IDC_MARGIN) Save(L"TrimMargin", v);
    else if (id == IDC_BLACKAT) {         // each threshold pushes the other one to keep the gap
        if (g_set.whiteAt + 10 > v) RegWrite(kAppKey, L"WhiteAt", v - 10);
        Save(L"BlackAt", v);
    } else if (id == IDC_WHITEAT) {
        if (v + 10 > g_set.blackAt) RegWrite(kAppKey, L"BlackAt", v + 10);
        Save(L"WhiteAt", v);
    }
    ShowAll();
}
static void OnInit() {
    Fonts();
    const struct { int id, lo, hi; } sliders[] = {{IDC_OPACITY, 0, 100}, {IDC_BLACKAT, 10, 250},
                                                  {IDC_WHITEAT, 0, 240}, {IDC_DELAY, 100, 1000}, {IDC_MARGIN, 0, 300}};
    for (auto& s : sliders) {
        SendDlgItemMessageW(g_dlg, s.id, TBM_SETRANGEMIN, FALSE, s.lo);
        SendDlgItemMessageW(g_dlg, s.id, TBM_SETRANGEMAX, TRUE, s.hi);
        SendDlgItemMessageW(g_dlg, s.id, TBM_SETPAGESIZE, 0, (s.hi - s.lo) / 10);
        SendDlgItemMessageW(g_dlg, s.id, TBM_SETLINESIZE, 0, s.id == IDC_DELAY ? 10 : 1);
    }
    const struct { int combo, text; } lists[] = {{IDC_STYLE, IDS_STYLE}, {IDC_RULE, IDS_RULE}};
    for (auto& l : lists) for (int i = 0; i < 3; i++) {
        wchar_t text[64];
        LoadStringW(nullptr, l.text + i, text, 64);
        SendDlgItemMessageW(g_dlg, l.combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
    }
    SendDlgItemMessageW(g_dlg, IDC_RULE, CB_SETCURSEL, 0, 0);
    SendDlgItemMessageW(g_dlg, IDC_EXE, CB_LIMITTEXT, MAX_PATH - 5, 0);
    const int tab = 100;                  // dialog units: start of the rule column
    SendDlgItemMessageW(g_dlg, IDC_RULES, LB_SETTABSTOPS, 1, reinterpret_cast<LPARAM>(&tab));
    ShowAll();
    ShowRules(nullptr);
    Theme();
}
static void OnCommand(int id, int code) {
    wchar_t exe[MAX_PATH + 66];
    DWORD rule;
    switch (id) {
    case IDCANCEL:      DestroyWindow(g_dlg); break;
    case IDC_AUTOSTART: SetAutostart(IsDlgButtonChecked(g_dlg, id)); break;
    case IDC_TRAY:      Save(L"TrayIcon", IsDlgButtonChecked(g_dlg, id)); break;
    case IDC_BROADCAST: Save(L"Broadcast", IsDlgButtonChecked(g_dlg, id)); break;
    case IDC_PAUSED:    Save(L"Paused", IsDlgButtonChecked(g_dlg, id)); break;
    case IDC_TRIM:      Save(L"Trim", IsDlgButtonChecked(g_dlg, id)); ShowAll(); break;
    case IDC_COLOR:     PickColor(); break;
    case IDC_STYLE:
        if (code != CBN_SELCHANGE) break;
        Save(L"Style", static_cast<DWORD>(SendDlgItemMessageW(g_dlg, id, CB_GETCURSEL, 0, 0)));
        ShowAll();
        break;
    case IDC_EXE:
        if (code != CBN_DROPDOWN) break;
        SendDlgItemMessageW(g_dlg, id, CB_RESETCONTENT, 0, 0);
        EnumWindows(ListApp, reinterpret_cast<LPARAM>(Item(id)));
        break;
    case IDC_RULES:
        if (code != LBN_SELCHANGE || !SelectedRule(exe, rule)) break;
        SetDlgItemTextW(g_dlg, IDC_EXE, exe);
        SendDlgItemMessageW(g_dlg, IDC_RULE, CB_SETCURSEL, rule, 0);
        EnableWindow(Item(IDC_REMOVE), TRUE);
        break;
    case IDC_ADD:       AddRule(); break;
    case IDC_REMOVE:    RemoveRule(); break;
    }
}
static INT_PTR CALLBACK DlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG:
        g_dlg = h;
        OnInit();
        return TRUE;
    case WM_COMMAND:
        OnCommand(LOWORD(wp), HIWORD(wp));
        return TRUE;
    case WM_HSCROLL:
        OnSlider(GetDlgCtrlID(reinterpret_cast<HWND>(lp)));
        return TRUE;
    case WM_NOTIFY: {
        const auto* nm = reinterpret_cast<const NMHDR*>(lp);
        if (!g_dark || nm->code != NM_CUSTOMDRAW || nm->idFrom < IDC_AUTOSTART || nm->idFrom > IDC_TRIM) return FALSE;
        const auto* cd = reinterpret_cast<const NMCUSTOMDRAW*>(lp);
        SetWindowLongPtrW(h, DWLP_MSGRESULT, cd->dwDrawStage == CDDS_PREPAINT ? DrawCheck(cd) : CDRF_DODEFAULT);
        return TRUE;
    }
    case WM_CTLCOLORSTATIC:
        if (reinterpret_cast<HWND>(lp) == Item(IDC_SWATCH)) return reinterpret_cast<INT_PTR>(g_swatch);
        [[fallthrough]];
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        if (!g_dark) return FALSE;
        const bool field = msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX;
        SetTextColor(reinterpret_cast<HDC>(wp), kDarkText);
        SetBkColor(reinterpret_cast<HDC>(wp), field ? kDarkField : kDarkBack);
        return reinterpret_cast<INT_PTR>(field ? g_field : g_back);
    }
    case WM_ACTIVATE:                     // the menu of the notification icon can pause too
        if (LOWORD(wp)) ShowAll();
        return FALSE;
    case WM_DPICHANGED:
        PostMessageW(h, WM_APP, 0, 0);    // after the dialog manager has scaled the window
        return FALSE;
    case WM_APP:
        Fonts();
        return TRUE;
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
        if (g_dark != WantDark()) Theme();
        return TRUE;
    case WM_DESTROY:
        PostQuitMessage(0);
        return TRUE;
    }
    return FALSE;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    if (HWND w = FindWindowW(kSettingsClass, nullptr)) {
        ShowWindow(w, SW_RESTORE);
        SetForegroundWindow(w);
        return 0;
    }
    const INITCOMMONCONTROLSEX icc = {sizeof icc, ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    g_back = CreateSolidBrush(kDarkBack);
    g_field = CreateSolidBrush(kDarkField);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefDlgProcW; wc.cbWndExtra = DLGWINDOWEXTRA; wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.lpszClassName = kSettingsClass;
    RegisterClassW(&wc);
    if (!CreateDialogParamW(inst, MAKEINTRESOURCEW(IDD_SETTINGS), nullptr, DlgProc, 0)) return 1;
    ShowWindow(g_dlg, show);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0)
        if (!IsDialogMessageW(g_dlg, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}
