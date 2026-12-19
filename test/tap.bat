@echo off
rem Tests the Explorer DLL in a XAML process of our own. Uses the C# compiler that comes with Windows.
setlocal
cd /d "%~dp0.."
where g++ >nul 2>nul || set "PATH=C:\msys64\mingw64\bin;%PATH%"
set OUT=bin\test
if not exist %OUT% mkdir %OUT%
g++ -std=c++17 -Os -shared -static -Wall -Wno-unknown-pragmas -fno-exceptions -fno-rtti -fno-threadsafe-statics ^
 -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A000008 ^
 -DAPP=L\"TaskbarChameleonTest\" -DBAR_TYPE=L\"Windows.UI.Xaml.Controls.UserControl\" -DBAR_WINDOW=L\"TaskbarChameleonTestBar\" ^
 src\tap.cpp -o %OUT%\tap.dll -lole32 -loleaut32 -luuid || exit /b 1
set NET=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319
set META=%WINDIR%\System32\WinMetadata
%NET%\csc.exe /nologo /platform:x64 /out:%OUT%\tap.exe /win32manifest:test\tap.manifest ^
 /r:%NET%\System.Runtime.dll /r:%NET%\System.Runtime.InteropServices.WindowsRuntime.dll /r:%NET%\System.Runtime.WindowsRuntime.dll ^
 /r:%META%\Windows.Foundation.winmd /r:%META%\Windows.UI.winmd /r:%META%\Windows.UI.Xaml.winmd test\tap.cs || exit /b 1
%OUT%\tap.exe "%CD%\%OUT%\tap.dll"
