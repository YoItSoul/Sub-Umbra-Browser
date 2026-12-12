@echo off
setlocal
set ROOT=%~dp0..\
set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
for /f "tokens=*" %%i in ('call "%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath') do set VSDIR=%%i
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist "%ROOT%obj" mkdir "%ROOT%obj"
cl /nologo /c /O2 /MT /W3 /WX /wd4244 /Fo"%ROOT%obj\monocypher-test.obj" "%ROOT%deps/monocypher/monocypher.c" || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W4 /WX /utf-8 /DUNICODE /D_UNICODE /Fo"%ROOT%obj\\" "%~dp0crypto-test.cpp" "%ROOT%obj\monocypher-test.obj" /Fe"%ROOT%obj\crypto-test.exe" || exit /b 1
"%ROOT%obj\crypto-test.exe"
