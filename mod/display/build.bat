@echo off
rem Builds PeggleDisplay.dll and the tests (32-bit, MSVC).
rem   build.bat <minhook folder> <output folder>
rem The output folder needs a short path; Windows tools fail on very long ones.
setlocal
if "%~2"=="" (echo usage: build.bat ^<minhook folder^> ^<output folder^> & exit /b 2)
set "SRC=%~dp0"
set "MH=%~f1"
if not exist "%~2" mkdir "%~2"
cd /d "%~2" || exit /b 1
if not defined VSCMD_VER call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" >nul 2>nul
copy /y "%SRC%*.cpp" . >nul & copy /y "%SRC%*.h" . >nul & copy /y "%SRC%shaders.hlsl" . >nul & copy /y "%SRC%tests\*.cpp" . >nul
fxc /nologo /O3 /T vs_4_0 /E VsMain /Vn g_VsMain /Fh shader_vs.h shaders.hlsl >nul || exit /b 1
fxc /nologo /O3 /T ps_4_0 /E PsMain /Vn g_PsMain /Fh shader_ps.h shaders.hlsl >nul || exit /b 1
set "OPT=/nologo /std:c++17 /EHsc /W4 /O2 /MT /DUNICODE /D_UNICODE"
cl /nologo /c /O2 /MT /W3 "%MH%\src\buffer.c" "%MH%\src\hook.c" "%MH%\src\trampoline.c" "%MH%\src\hde\hde32.c" || exit /b 1
set "MHO=buffer.obj hook.obj trampoline.obj hde32.obj"
cl %OPT% /I"%MH%\include" /LD display.cpp presenter.cpp %MHO% /Fe:PeggleDisplay.dll /link user32.lib gdi32.lib || exit /b 1
cl %OPT% unit_test.cpp presenter.cpp /Fe:unit_test.exe /link user32.lib gdi32.lib || exit /b 1
cl %OPT% /I"%MH%\include" /LD other_mod.cpp %MHO% /Fe:other_mod.dll /link user32.lib || exit /b 1
cl %OPT% dummy_game.cpp /Fe:dummy_game.exe /link /BASE:0x10000000 /DYNAMICBASE:NO user32.lib gdi32.lib ddraw.lib dxguid.lib || exit /b 1
echo built in %CD%
