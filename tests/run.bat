@echo off
rem Tests that need no game and no graphics card. First build.bat, then: tests\run.bat [folder for pictures] [reference]
setlocal
cd /d "%~dp0.."
if not exist build\tests mkdir build\tests
for %%a in (laid plain) do dxc -nologo -T ps_6_6 -E %%a -Vn k_%%a -Fh build\tests\%%a.h tests\stand_in.hlsl >nul || exit /b 1
cl /nologo /std:c++17 /O2 /EHsc /MT /utf-8 /W3 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /Isrc /Ibuild\shaders /Ibuild\tests /Fobuild\tests\ tests\draw_test.cpp src\render\*.cpp /link /OUT:build\tests\draw_test.exe >build\tests\log.txt || (type build\tests\log.txt & exit /b 1)
cl /nologo /std:c++17 /O2 /EHsc /MT /utf-8 /W3 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /Isrc /Ithird_party\minhook\include /Fobuild\tests\ tests\snow_test.cpp third_party\minhook\src\*.c third_party\minhook\src\hde\hde64.c /link /OUT:build\tests\snow_test.exe >build\tests\log2.txt || (type build\tests\log2.txt & exit /b 1)
build\tests\snow_test.exe || exit /b 1
cl /nologo /std:c++17 /O2 /EHsc /MT /utf-8 /W3 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /Isdk /Isrc /Ibuild\shaders /Fobuild\tests\ tests\late_test.cpp src\drawing.cpp src\render\*.cpp /link d3d12.lib dxgi.lib dxguid.lib /OUT:build\tests\late_test.exe >build\tests\log4.txt || (type build\tests\log4.txt & exit /b 1)
cl /nologo /O2 /MT /LD tests\late_other.cpp /Fobuild\tests\ /link /OUT:build\tests\late_other.dll /IMPLIB:build\tests\late_other.lib >nul || exit /b 1
for %%C in (normal late taken beside foreign) do build\tests\late_test.exe %%C || exit /b 1
for %%k in (1 2 3) do cl /nologo /std:c++17 /O2 /EHsc /MT /LD /DKIND=%%k tests\other_mod.cpp /Fobuild\tests\other%%k.obj /link /OUT:build\tests\other%%k.asi /IMPLIB:build\tests\other.lib >build\tests\log3.txt || (type build\tests\log3.txt & exit /b 1)
set FAILED=0
build\tests\draw_test.exe %* || set FAILED=1
rem A layer that binds each picture of the draw by itself.
set TEST_BOUND=1
build\tests\draw_test.exe build\tests || set FAILED=1
set TEST_BOUND=
set TEST_QUICK=1
rem Drivers whose open lists have tables of their own, and other mods before and after this one.
for %%t in (fixed moving) do call :company %%t "" ""
for %%t in (fixed moving) do for %%k in (1 2 3) do call :company %%t build\tests\other%%k.asi ""
for %%t in (fixed moving) do for %%k in (1 2 3) do call :company %%t "" build\tests\other%%k.asi
for %%k in (1 2 3) do call :company "" build\tests\other%%k.asi ""
for %%k in (1 2 3) do call :company "" "" build\tests\other%%k.asi
if %FAILED%==0 (echo ALL TESTS GOOD) else echo SOME TESTS FAILED
exit /b %FAILED%
:company
set "TEST_TABLES=%~1"
set "TEST_BEFORE=%~2"
set "TEST_AFTER=%~3"
build\tests\draw_test.exe build\tests >build\tests\last.txt 2>&1 && (echo ok: tables %1, before %2, after %3) || (echo FAILED: tables %1, before %2, after %3& findstr /v /b "ok" build\tests\last.txt& set FAILED=1)
exit /b 0
