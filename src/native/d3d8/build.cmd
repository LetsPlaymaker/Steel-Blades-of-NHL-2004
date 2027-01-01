@echo off
rem Builds the Steel Blades d3d8.dll (32-bit, like the game). Output: work\build\d3d8\d3d8.dll
setlocal
set ROOT=%~dp0..\..\..
set OUT=%ROOT%\work\build\d3d8
if not exist "%OUT%" mkdir "%OUT%"
rem Compiler temp files next to the output: drive C: may be full.
if not exist "%OUT%\tmp" mkdir "%OUT%\tmp"
set "TMP=%OUT%\tmp"
set "TEMP=%OUT%\tmp"
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
cl /nologo /std:c++17 /O2 /W4 /WX /EHsc /MT /LD /D_CRT_SECURE_NO_WARNINGS ^
   "%~dp0d3d8main.cpp" "%~dp0device8.cpp" "%~dp0resources8.cpp" "%~dp0shaders8.cpp" "%~dp0filetrace.cpp" "%~dp0frontend.cpp" "%~dp0display.cpp" "%~dp0frames.cpp" "%~dp0patches.cpp" "%~dp0mute.cpp" "%~dp0controlscale.cpp" "%~dp0userdata.cpp" "%~dp0crashlog.cpp" "%~dp0scriptlife.cpp" "%~dp0scripterrors.cpp" "%~dp0envlog.cpp" "%~dp0net.cpp" "%~dp0autokey.cpp" "%~dp0dinput8.cpp" "%~dp0gamepad.cpp" "%~dp0soundlog.cpp" "%~dp0text.cpp" "%~dp0htmltext.cpp" "%~dp0camera.cpp" "%~dp0watch.cpp" "%~dp0arrow.cpp" "%~dp0fight.cpp" "%~dp0loadscreen.cpp" "%~dp0music.cpp" "%~dp0timing.cpp" "%~dp0clock.cpp" "%~dp0gfx.cpp" "%~dp0registry.cpp" "%~dp0pbptrace.cpp" "%~dp0seasonyear.cpp" "%~dp0hdfiles.cpp" "%~dp0jerseyslots.cpp" ^
   /Fo"%OUT%\\" /Fe"%OUT%\d3d8.dll" /link /MAP:"%OUT%\d3d8.map" /DEF:"%~dp0d3d8.def" d3d9.lib winmm.lib user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib ws2_32.lib dxguid.lib d2d1.lib d3d11.lib hid.lib setupapi.lib || exit /b 1
