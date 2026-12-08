@echo off
setlocal
cd /d "%~dp0"

for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo Visual Studio not found & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

if not exist build mkdir build
if not exist build\obj mkdir build\obj

fxc /nologo /T cs_5_0 /E main /O3 /Vn g_tonemap_cs /Fh build\tonemap_cs.h src\tonemap.hlsl || exit /b 1

set MH=third_party\minhook\src
cl /nologo /O2 /MT /std:c++20 /EHsc /W3 /utf-8 /DNDEBUG /DUNICODE /D_UNICODE ^
   /Ithird_party\minhook\include /Ibuild /Fobuild\obj\ /LD ^
   src\dllmain.cpp src\hdr_capture.cpp src\version_proxy.cpp ^
   %MH%\buffer.c %MH%\hook.c %MH%\trampoline.c %MH%\hde\hde64.c ^
   /Febuild\version.dll /link d3d11.lib dxgi.lib user32.lib gdi32.lib dwmapi.lib || exit /b 1

cl /nologo /O2 /MT /std:c++20 /EHsc /W3 /utf-8 /DUNICODE /D_UNICODE /Fobuild\obj\ ^
   test\hdrtest.cpp /Febuild\hdrtest.exe /link dxgi.lib user32.lib gdi32.lib dwmapi.lib version.lib || exit /b 1

echo.
echo Build OK: build\version.dll
