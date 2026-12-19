// TaskbarChameleon.Tap DLL: Explorer loads it through the XAML diagnostics API. It sets Opacity=0 on the
// taskbar background (BackgroundFill) and on its top line (BackgroundStroke). No hooks, no code patches.
// AdviseVisualTreeChange walks every XAML root in Explorer and Windows may abort the process if one of them
// is not valid, so it is called ONCE per Explorer: the DLL stays subscribed, remembers the elements and
// waits for the next resident when the current one ends.
#include "common.h"
#include <ocidl.h>
#include <oleauto.h>
#include <xamlom.h>

#ifndef BAR_TYPE                          // test/host.cs cannot create the real type
#define BAR_TYPE L"Taskbar.TaskbarBackground"
#endif

#ifdef TAP_LOG                            // build with -DTAP_LOG: writes %TEMP%\TaskbarChameleon.Tap.log
static void Log(const wchar_t* fmt, ...) {
    wchar_t path[MAX_PATH], buf[600];
    GetTempPathW(MAX_PATH, path); lstrcatW(path, APP L".Tap.log");
    va_list ap; va_start(ap, fmt); int n = wvsprintfW(buf, fmt, ap); va_end(ap);
    buf[n++] = L'\r'; buf[n++] = L'\n';
    HANDLE f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    DWORD w; WriteFile(f, buf, n * 2, &w, nullptr); CloseHandle(f);
}
#else
#define Log(...) ((void)0)
#endif

static bool Same(BSTR a, const wchar_t* b) { return a && !lstrcmpW(a, b); }

struct Handles {                          // small set of elements
    InstanceHandle items[32] = {};
    bool Has(InstanceHandle h) const {
        for (InstanceHandle i : items) if (h && i == h) return true;
        return false;
    }
    void Replace(InstanceHandle from, InstanceHandle to) {   // (0, h) adds; (h, 0) removes
        for (InstanceHandle& i : items) if (i == from) { i = to; return; }
    }
};

class Tap final : public IObjectWithSite, public IVisualTreeServiceCallback2 {
    LONG refs = 1;
    IVisualTreeService2* tree = nullptr;
    volatile LONG hide = 0;               // written by our thread, applied on the taskbar's
    // Everything below is used only on the taskbar's UI thread: touching XAML from another one kills Explorer.
    DWORD barThread = 0;
    HWND volatile msgWnd = nullptr;       // message window that brings us back to that thread
    Handles parents, targets;             // TaskbarBackground and its containers / rectangles to hide

    void Apply(InstanceHandle h) {
        unsigned prop = 0;
        HRESULT hr = tree->GetPropertyIndex(h, L"UIElement.Opacity", &prop);
        if (SUCCEEDED(hr) && !hide) hr = tree->ClearProperty(h, prop);
        else if (SUCCEEDED(hr)) {
            BSTR type = SysAllocString(L"Double"), zero = SysAllocString(L"0");
            InstanceHandle value = 0;
            hr = tree->CreateInstance(type, zero, &value);
            if (SUCCEEDED(hr)) hr = tree->SetProperty(h, value, prop);
            SysFreeString(type); SysFreeString(zero);
        }
        Log(L"hide=%d %08lx", hide, hr);
    }
    static LRESULT CALLBACK OnMessage(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg != WM_APP) return DefWindowProcW(w, msg, wp, lp);
        auto* t = reinterpret_cast<Tap*>(lp);
        for (InstanceHandle h : t->targets.items) if (h) t->Apply(h);
        return 0;
    }
    HANDLE ReadOwner() {                  // updates hide; returns the resident's process, or nullptr
        const HWND w = FindWindowW(APP, nullptr);
        DWORD pid = 0;
        if (w) GetWindowThreadProcessId(w, &pid);
        const HANDLE owner = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
        InterlockedExchange(&hide, owner && GetWindowLongPtrW(w, GWLP_USERDATA) == 1);
        return owner;
    }
    void Work() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        CreateMutexW(nullptr, FALSE, kTapMutex);             // lives as long as Explorer: says we are already in
        if (GetLastError() == ERROR_ALREADY_EXISTS) return;
        HANDLE wait[2] = {CreateEventW(nullptr, FALSE, FALSE, kTapWake), ReadOwner()};
        const HRESULT hr = tree->AdviseVisualTreeChange(this);
        Log(L"Advise %08lx owner=%p hide=%d", hr, wait[1], hide);
        if (FAILED(hr)) return;
        for (;;) {                        // the resident changed its mind or died
            WaitForMultipleObjects(wait[1] ? 2 : 1, wait, FALSE, INFINITE);
            if (wait[1]) CloseHandle(wait[1]);
            wait[1] = ReadOwner();
            if (msgWnd) PostMessageW(msgWnd, WM_APP, 0, reinterpret_cast<LPARAM>(this));
        }
    }
    static DWORD WINAPI Thread(void* self) {
        auto* t = static_cast<Tap*>(self);
        t->Work();
        t->Release();
        return 0;
    }

public:
    virtual ~Tap() { if (tree) tree->Release(); }
    static void* operator new(size_t n) noexcept { return HeapAlloc(GetProcessHeap(), 0, n); }   // avoids libstdc++
    static void operator delete(void* p) { HeapFree(GetProcessHeap(), 0, p); }

    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        if (IsEqualIID(id, IID_IUnknown) || IsEqualIID(id, IID_IObjectWithSite)) *out = static_cast<IObjectWithSite*>(this);
        else if (IsEqualIID(id, __uuidof(IVisualTreeServiceCallback)) || IsEqualIID(id, __uuidof(IVisualTreeServiceCallback2)))
            *out = static_cast<IVisualTreeServiceCallback2*>(this);
        else { *out = nullptr; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release() override {
        const LONG n = InterlockedDecrement(&refs);
        if (!n) delete this;
        return n;
    }

    STDMETHODIMP SetSite(IUnknown* s) override {
        if (!s || tree) return S_OK;      // the thread keeps its reference
        const HRESULT hr = s->QueryInterface(__uuidof(IVisualTreeService2), reinterpret_cast<void**>(&tree));
        Log(L"SetSite %08lx", hr);
        if (FAILED(hr)) return hr;
        AddRef();                         // Advise cannot be called from inside SetSite: own thread
        HANDLE t = CreateThread(nullptr, 64 * 1024, Thread, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (t) CloseHandle(t); else Release();
        return S_OK;
    }
    STDMETHODIMP GetSite(REFIID id, void** out) override {
        *out = nullptr;
        return tree ? tree->QueryInterface(id, out) : E_FAIL;
    }

    STDMETHODIMP OnVisualTreeChange(ParentChildRelation rel, VisualElement el, VisualMutationType change) override {
        const bool isBar = change == Add && Same(el.Type, BAR_TYPE);
        if (isBar && !barThread) {
            msgWnd = CreateWindowExW(0, L"Static", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
            if (!msgWnd) return S_OK;     // no way to undo the change: better not to make it
            SetWindowLongPtrW(msgWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(OnMessage));
            barThread = GetCurrentThreadId();
        }
        if (GetCurrentThreadId() != barThread) return S_OK;   // Explorer has more XAML threads
        if (change != Add) {
            parents.Replace(el.Handle, 0);
            targets.Replace(el.Handle, 0);
        } else if (isBar) parents.Replace(0, el.Handle);
        else if (parents.Has(rel.Parent)) {
            if (Same(el.Name, L"BackgroundFill") || Same(el.Name, L"BackgroundStroke")) {
                targets.Replace(0, el.Handle);
                if (hide) Apply(el.Handle);
            } else parents.Replace(0, el.Handle);
        }
        return S_OK;
    }
    STDMETHODIMP OnElementStateChanged(InstanceHandle, VisualElementState, LPCWSTR) override { return S_OK; }
};

class Factory final : public IClassFactory {
public:
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        if (IsEqualIID(id, IID_IUnknown) || IsEqualIID(id, IID_IClassFactory)) { *out = this; return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }     // static: never destroyed
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID id, void** out) override {
        *out = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        auto* t = new Tap;
        if (!t) return E_OUTOFMEMORY;
        const HRESULT hr = t->QueryInterface(id, out);
        t->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL) override { return S_OK; }
};

extern "C" __declspec(dllexport) HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID id, void** out) {
    static Factory factory;
    *out = nullptr;
    return IsEqualCLSID(clsid, kTapClsid) ? factory.QueryInterface(id, out) : CLASS_E_CLASSNOTAVAILABLE;
}
// Never unloaded while running: XAML could keep pointers to it. It goes away when Explorer restarts.
extern "C" __declspec(dllexport) HRESULT WINAPI DllCanUnloadNow() { return S_FALSE; }
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(inst);
    return TRUE;
}
