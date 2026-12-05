@echo off
rem Builds N2CDA.dll (32 bit) with Visual Studio 2019/2022 (C++ desktop workload).
rem Output: ..\dist\N2CDA.dll
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" ( echo vswhere.exe not found - install Visual Studio Build Tools & exit /b 1 )
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS ( echo No Visual Studio with C++ tools found & exit /b 1 )
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist ..\dist mkdir ..\dist
if not exist obj mkdir obj
cl /nologo /O2 /W3 /MT /LD /D_CRT_SECURE_NO_WARNINGS /Foobj\ n2cda.c n2reg.c n2diag.c n2patch.c n2setup.c n2wave.c n2audio.cpp ^
   /link /DEF:n2cda.def /OUT:..\dist\N2CDA.dll /IMPLIB:obj\n2cda.lib winmm.lib user32.lib advapi32.lib kernel32.lib ole32.lib || exit /b 1
del /q ..\dist\N2CDA.exp 2>nul
echo Built ..\dist\N2CDA.dll
