@echo off
rem Builds Snowfall.asi with the Visual Studio 2022 C++ tools (or newer) and the Windows SDK. See README.md.
setlocal EnableExtensions
cd /d "%~dp0"
where cl >nul 2>&1
if not errorlevel 1 goto have_cl
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%I in (`""%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath"`) do call "%%I\VC\Auxiliary\Build\vcvars64.bat" >nul
where cl >nul 2>&1
if errorlevel 1 echo The Visual Studio C++ tools were not found.& exit /b 1
:have_cl
if not exist build\shaders mkdir build\shaders
for %%S in (whole:vs lie:ps distance_kept:ps roofs_kept:ps proof:ps) do for /f "tokens=1,2 delims=:" %%a in ("%%S") do (
  dxc -nologo -O3 -Qstrip_debug -Qstrip_reflect -T %%b_6_6 -E %%a -Vn k_%%a -Fh build\shaders\%%a.h src\render\ground.hlsl >nul || exit /b 1
  if not %%a==whole dxc -nologo -O3 -Qstrip_debug -Qstrip_reflect -D BOUND -T %%b_6_6 -E %%a -Vn k_%%a_bound -Fh build\shaders\%%a_bound.h src\render\ground.hlsl >nul || exit /b 1
)
for %%S in (gather:cs flake:vs paint:ps) do for /f "tokens=1,2 delims=:" %%a in ("%%S") do (
  fxc /nologo /O3 /Qstrip_debug /Qstrip_reflect /T %%b_5_1 /E %%a /Vn k_%%a /Fh build\shaders\%%a.h src\render\flakes.hlsl >nul 2>&1 || exit /b 1
)
lib /nologo /machine:x64 /def:sdk\loader.def /out:build\loader.lib >nul || exit /b 1
rc /nologo /fo build\version.res src\version.rc || exit /b 1
set "OPT=/nologo /O2 /GL /Gw /Gy /MT /utf-8 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /Isdk /Isrc /Ibuild\shaders /Ithird_party\minhook\include /Fobuild\ /MP4"
cl %OPT% /c /W3 third_party\minhook\src\*.c third_party\minhook\src\hde\hde64.c || exit /b 1
cl %OPT% /std:c++17 /EHsc /W4 /wd4324 /wd4127 /LD src\*.cpp src\render\*.cpp build\buffer.obj build\hook.obj build\trampoline.obj build\hde64.obj /link /LTCG /OPT:REF /OPT:ICF /DEBUG:NONE /Brepro /emittoolversioninfo:no build\version.res build\loader.lib user32.lib /OUT:build\Snowfall.asi /IMPLIB:build\Snowfall.lib || exit /b 1
echo Built build\Snowfall.asi
