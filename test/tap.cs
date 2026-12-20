// Tests the DLL in our own XAML process, never in Explorer. Run it with tap.bat.
// The same program plays three parts: XAML host and test (no arguments), resident, and injector.
using System; using System.Diagnostics; using System.Runtime.InteropServices; using System.Threading;
using Windows.UI.Xaml; using Windows.UI.Xaml.Controls; using Windows.UI.Xaml.Hosting; using Windows.UI.Xaml.Shapes;

[ComImport, Guid("3cbcf1bf-2f76-4e9c-96ab-e84b37972554"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface INative { void AttachToWindow(IntPtr h); IntPtr WindowHandle { get; } }

class Program {
    const string App = "TaskbarChameleonTest";
    struct Msg { public IntPtr h; public uint m; public IntPtr w, l; public uint t; public int x, y; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct WndClass { public uint style; public IntPtr proc; public int a, b; public IntPtr inst, icon, cursor, back; public string menu, name; }
    [DllImport("user32", CharSet = CharSet.Unicode)] static extern ushort RegisterClassW(ref WndClass c);
    [DllImport("user32", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowW(string c, string t);
    [DllImport("user32", CharSet = CharSet.Unicode)] static extern IntPtr CreateWindowExW(int ex, string c, string n, uint s, int x, int y, int w, int h, IntPtr p, IntPtr m, IntPtr i, IntPtr l);
    [DllImport("user32")] static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f);
    [DllImport("user32")] static extern IntPtr SetWindowLongPtrW(IntPtr h, int i, IntPtr v);
    [DllImport("user32")] static extern int SetWindowRgn(IntPtr h, IntPtr r, bool redraw);
    [DllImport("user32")] static extern int GetWindowRgn(IntPtr h, IntPtr r);
    [DllImport("gdi32")] static extern IntPtr CreateRectRgn(int l, int t, int r, int b);
    [DllImport("user32")] static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32")] static extern int GetMessageW(out Msg m, IntPtr h, uint a, uint b);
    [DllImport("user32")] static extern bool TranslateMessage(ref Msg m);
    [DllImport("user32")] static extern IntPtr DispatchMessageW(ref Msg m);
    [DllImport("kernel32", CharSet = CharSet.Unicode)] static extern IntPtr GetModuleHandleW(string n);
    [DllImport("kernel32", CharSet = CharSet.Ansi)] static extern IntPtr GetProcAddress(IntPtr m, string n);
    [DllImport("Windows.UI.Xaml.dll", CharSet = CharSet.Unicode)]
    static extern int InitializeXamlDiagnosticsEx(string end, int pid, string x, string dll, Guid clsid, string data);

    static Rectangle[] parts = new Rectangle[4];
    static volatile string seen = "";
    static int failures;
    static StackPanel both;
    static DesktopWindowXamlSource[] sources = new DesktopWindowXamlSource[2];

    static UIElement Bar(int k) {
        parts[k] = new Rectangle { Name = "BackgroundFill" };
        parts[k + 1] = new Rectangle { Name = "BackgroundStroke" };
        var g = new Grid(); g.Children.Add(parts[k]); g.Children.Add(parts[k + 1]);
        return new Border { Child = new UserControl { Content = g } };   // tap.bat builds the DLL to look for UserControl
    }
    static void Register(string name) {
        var c = new WndClass { name = name, proc = GetProcAddress(GetModuleHandleW("user32.dll"), "DefWindowProcW") };
        RegisterClassW(ref c);
    }
    static void Show(int i, UIElement content) {                         // one window per monitor, as Explorer does
        IntPtr top = CreateWindowExW(0x08000080, App + "Bar", "", 0x90000000, -30000, -30000, 400, 100, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
        sources[i] = new DesktopWindowXamlSource();
        var native = (INative)(object)sources[i];
        native.AttachToWindow(top);
        SetWindowPos(native.WindowHandle, IntPtr.Zero, 0, 0, 400, 100, 0x40);
        sources[i].Content = content;
    }
    static void OnUi(Windows.UI.Core.DispatchedHandler work) {
        var ignored = both.Dispatcher.RunAsync(Windows.UI.Core.CoreDispatcherPriority.Normal, work);
    }
    static void Expect(string step, string want) {
        for (int i = 0; i < 100 && seen != want; i++) Thread.Sleep(30);
        Thread.Sleep(200);
        bool ok = seen == want; if (!ok) failures++;
        Console.WriteLine("{0,-42} {1}  {2}", step, seen, ok ? "OK" : "FAILED");
    }
    static void Check(string step, bool ok) {
        if (!ok) failures++;
        Console.WriteLine("{0,-42} {1}", step, ok ? "OK" : "FAILED");
    }
    static Process Resident(bool hide) {
        var p = Process.Start(new ProcessStartInfo(Process.GetCurrentProcess().MainModule.FileName, "resident") { UseShellExecute = false });
        while (FindWindowW(App, null) == IntPtr.Zero) Thread.Sleep(20);
        Hide(hide);
        return p;
    }
    static void Hide(bool on) {
        PostMessageW(FindWindowW(App, null), 0x8000, (IntPtr)(on ? 1 : 0), IntPtr.Zero);
        Thread.Sleep(50);
        EventWaitHandle wake;
        if (EventWaitHandle.TryOpenExisting("Local\\" + App + ".Wake", out wake)) wake.Set();
    }
    static void Inject(string dll) {
        var p = Process.Start(new ProcessStartInfo(Process.GetCurrentProcess().MainModule.FileName,
            "inject " + Process.GetCurrentProcess().Id + " \"" + dll + "\"") { UseShellExecute = false });
        p.WaitForExit();
        if (p.ExitCode != 0) { failures++; Console.WriteLine("injection failed: {0:x8}", p.ExitCode); }
    }
    static void Test(string dll) {
        const string shown = "1 1 1 1", hidden = "0 0 0 0";
        Expect("before", shown);
        var r = Resident(false);
        Inject(dll);              Expect("loaded while the style is 'untouched'", shown);
        Hide(true);               Expect("to transparent", hidden);
        Hide(false);              Expect("back to untouched", shown);
        for (int i = 0; i < 21; i++) Hide(i % 2 == 0);
        Expect("21 quick changes", hidden);
        IntPtr bar = FindWindowW(App + "Bar", null);
        SetWindowRgn(bar, CreateRectRgn(10, 0, 50, 50), true);
        Check("taskbar trimmed by the resident", GetWindowRgn(bar, CreateRectRgn(0, 0, 0, 0)) != 0);
        r.Kill();                 Expect("resident killed", shown);
        Check("and it is whole again", GetWindowRgn(bar, CreateRectRgn(0, 0, 0, 0)) == 0);
        r = Resident(true);       Expect("new resident, same DLL", hidden);
        OnUi(() => both.Children[1] = Bar(2));
                                  Expect("taskbar replaced later", hidden);
        for (int i = 0; i < 200; i++) { OnUi(() => both.Children[1] = Bar(2)); if (i % 10 == 0) Hide(i % 20 != 0); }
        Hide(true);               Expect("200 replacements while it changes", hidden);
        OnUi(() => Show(1, Bar(2)));
                                  Expect("taskbar of a monitor connected later", hidden);
        Inject(dll);              Expect("second injection is ignored", hidden);
        Hide(false);              Expect("the first DLL still obeys", shown);
        SetWindowRgn(bar, CreateRectRgn(0, 0, 50, 50), true);
        r.Kill(); Thread.Sleep(500);
        Check("a region of Explorer is left alone", GetWindowRgn(bar, CreateRectRgn(0, 0, 0, 0)) != 0);
        Console.WriteLine("failures={0}", failures);
        Environment.Exit(failures);
    }
    static void Pump(bool resident, IntPtr w) {
        Msg m;
        while (GetMessageW(out m, IntPtr.Zero, 0, 0) > 0) {
            if (resident && m.m == 0x8000) SetWindowLongPtrW(w, -21, m.w);
            TranslateMessage(ref m); DispatchMessageW(ref m);
        }
    }
    [STAThread] static int Main(string[] a) {
        if (a[0] == "inject") {
            int hr = 0;
            for (int i = 1; i <= 16; i++) {
                hr = InitializeXamlDiagnosticsEx("VisualDiagConnection" + i, int.Parse(a[1]), null, a[2],
                    new Guid("674793C2-EADE-413A-9202-52A8CBB4F109"), null);
                if (hr != unchecked((int)0x80070490)) break;
            }
            return hr;
        }
        if (a[0] == "resident") {
            Register(App);
            Pump(true, CreateWindowExW(0, App, App, 0x80000000, 0, 0, 0, 0, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero));
            return 0;
        }
        var manager = WindowsXamlManager.InitializeForCurrentThread();
        both = new StackPanel(); both.Children.Add(Bar(0)); both.Children.Add(Bar(2));   // two monitors
        Register(App + "Bar");
        Show(0, both);
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(20) };
        timer.Tick += (o, e) => seen = parts[0].Opacity + " " + parts[1].Opacity + " " + parts[2].Opacity + " " + parts[3].Opacity;
        timer.Start();
        new Thread(() => Test(a[0])) { IsBackground = true }.Start();
        Pump(false, IntPtr.Zero);
        GC.KeepAlive(manager);
        return 1;
    }
}
