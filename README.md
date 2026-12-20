<p align="center"><img src="docs/logo.png" width="160" alt="TaskbarChameleon"></p>

# TaskbarChameleon

*[Leer en español](README.es.md)*

A transparent Windows 11 taskbar whose icons are always readable: they turn **black** over a light background and
**white** over a dark one, by themselves.

<p align="center"><img src="docs/demo.gif" width="640" alt="The taskbar icons turn black over light windows and white over dark ones"></p>

It is a tiny native program (C++ and Win32, no dependencies) built to be forgotten: it sleeps until something changes on
the screen, and with the taskbar hidden it does nothing at all.

| Taskbar | Private memory | CPU, of a single core |
|---|---|---|
| Hidden | 0.81 MB | 0.0003 % |
| In view | 0.81 MB | 0.011 % |
| In view, moving the mouse nonstop | 0.81 MB | 0.035 % |

<sub>Private working set (1.2 MB of committed memory) and CPU cycles over one minute, on Windows 11 25H2 with two monitors.</sub>

## Requirements

- Windows 11 22H2 or later, 64-bit (x64).
- **It has only been tested on 25H2 (build 26200).** It should work on the others, but nobody has checked.

## Download

Get it from [Releases](https://github.com/SalvaCB-git/TaskbarChameleon/releases):

- **`TaskbarChameleon-x.y.z-setup.exe`**: installer. It does not ask for administrator rights, starts with Windows, and is
  removed from *Settings > Apps > Installed apps*.
- **`TaskbarChameleon-x.y.z-portable.zip`**: extract it anywhere and run `TaskbarChameleon.exe`. It starts with Windows
  only if you tick the box in its settings.

The files have no digital signature, so Windows SmartScreen will show *"Windows protected your PC"* the first time.
If you trust this project, choose *More info > Run anyway*. Otherwise, you can [build it yourself](#building).

Close TranslucentTB or any similar tool first: they do the same job and get in each other's way.

## Settings

Click the icon in the notification area. If you have hidden it, open TaskbarChameleon again. Everything applies at once.

| Setting | What it does |
|---|---|
| Start with Windows | Opens with your session |
| Show the icon | The notification area icon, black or white like the others, with *Settings*, *Pause* and *Exit and restore* |
| Adapt the icons of other apps too | Tells every app about the change, so that those that follow the Windows theme (OneDrive, for example) adapt theirs |
| Pause | Gives Windows its original taskbar and theme until you resume |
| Taskbar style | Transparent, a color tint with the opacity you choose, or leave it as it is |
| Keep active only the area around the icons | The rest of the taskbar is not drawn, and clicks there reach the window behind it. An auto-hidden taskbar still unfolds from any point of the edge. It follows the icons as programs open and close, with the margin you choose. Off by default |
| Icon color | Background brightness at which icons turn black, and at which they go back to white. In between nothing changes, so they do not flicker |
| Wait before changing | How long the screen must be still before it is checked |
| Rules for the active app | Always white, always black or no changes while a given program is active |

The window and the menu are in English or Spanish, following the Windows display language.

## Please read: the risk of the transparent style

Windows has no official way to remove the taskbar background. The transparent and tinted styles load a small DLL into
Windows Explorer through the XAML diagnostics API. It patches no code: it only makes two rectangles invisible, and it
puts them back when the app closes or dies.

Finding those rectangles has a small risk: if Explorer is in a bad moment, Windows may close it. It opens again by
itself in a few seconds, but folder windows are lost. It happened once during development, with an earlier version that
repeated that step. Now it is done **only once each time Explorer starts**, and if Explorer restarts several times in a
row, the app stops trying.

If you do not want that risk, choose **Leave as it is**: nothing is loaded and the icons still adapt, to what is right
above the taskbar.

## Updating

Install the new version over the old one; your settings are kept. Explorer cannot let go of the DLL it is using, so it
keeps the previous one, which still works, **until you next sign in**.

With the portable version, choose *Exit and restore*, extract the new files over the old ones and open it again. You can
delete `TaskbarChameleon.Tap-*.dll` files of other versions after signing in again.

## Uninstalling

Use *Settings > Apps > Installed apps*. The taskbar and the theme go back to how they were, even if the app had crashed
before. If Explorer is still using the DLL, that 16 KB file waits in your
temporary folder; it does nothing there. With the portable version, untick *Start with Windows*, choose *Exit and restore* and delete the folder.

If the app dies and you no longer have it, the original theme can be set in *Settings > Personalization > Colors*.

## Known limits

- The Windows theme is shared by all monitors: with two taskbars in view over different backgrounds, the last one to
  appear decides. The Start menu and quick settings use that same theme, so they change with it.
- Icons of apps that do not follow the Windows theme do not change.
- A video that changes brightness while you touch nothing does not trigger a check.
- If you pick in Windows Settings the same theme the app has just applied, it cannot notice, and on closing it goes back
  to the previous one.
- The active area needs centered icons, the Windows 11 default; with left-aligned ones the whole taskbar stays active. It
  leaves out the Widgets button and the right click on the empty part of the taskbar. With several monitors and button
  labels, or different buttons on each taskbar, a secondary one may stay whole.
- If the app dies while the taskbar is trimmed and the style is *Leave as it is*, open it again to get the whole taskbar back.
- With a taskbar that is always visible, it keeps checking the screen during full-screen games. Pause it, or make a rule.
- A Windows update may rename the taskbar parts that the DLL looks for. The background would come back and, with it, the
  icons would stop adapting: choose *Leave as it is* until there is a new version.

## Privacy

It never connects to the Internet. It reads a few rows of pixels behind the taskbar, averages them and forgets them.
Settings live in `HKCU\Software\TaskbarChameleon`.

## Building

With MinGW-w64 from [MSYS2](https://www.msys2.org/) (`pacman -S mingw-w64-x86_64-gcc`):

```bat
build.bat
```

`build.bat package` also makes the ZIP and, with [Inno Setup 6](https://jrsoftware.org/isinfo.php), the installer.
Pushing a `v1.2.3` tag makes GitHub Actions build both and publish a release; the tag must match `src/version.h`.

| File | Contents |
|---|---|
| `src/main.cpp` | The resident: events, sampling, theme, icon, and the short-lived process that loads the DLL |
| `src/tap.cpp` | The DLL that hides the taskbar background |
| `src/settings.cpp` | The settings window, a separate program so that it uses no memory once closed |
| `src/common.h` | Names, settings and the contract between the three |
| `installer/setup.iss` | Installer |
| `test/tap.bat` | Tests the DLL in a XAML process of its own. **Run it before letting a change near Explorer** |
| `test/scenario.cpp` | End-to-end test on the real taskbar; the command is in its first lines |

To see what it is doing, run `TaskbarChameleon.exe --debug`. `--exit` closes it and restores everything.

### Rules the code must keep

- `AdviseVisualTreeChange` is called once per Explorer, never again: it is the step that can close it.
- XAML properties are changed only on the taskbar's UI thread.
- The names shared with the DLL never change between versions: Explorer may still be using the previous one.
- The resident never loads `Windows.UI.Xaml.dll`, nor leaves timers running with every taskbar hidden.

## License

[MIT](LICENSE)
