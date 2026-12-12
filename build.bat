@echo off
setlocal
set ROOT=%~dp0
set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
for /f "tokens=*" %%i in ('call "%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath') do set VSDIR=%%i
if not defined VSDIR ( echo Visual Studio C++ tools not found & exit /b 1 )
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

set WV2=%ROOT%deps\webview2\build\native
if not exist "%ROOT%bin" mkdir "%ROOT%bin"
if not exist "%ROOT%obj" mkdir "%ROOT%obj"

cl /nologo /c /O1 /MT /W3 /WX /wd4244 /Fo"%ROOT%obj\monocypher-tools.obj" "%ROOT%deps\monocypher\monocypher.c" || exit /b 1
cl /nologo /c /O1 /Gw /guard:cf /GL /Gy /MT /W3 /WX /wd4244 /DNDEBUG /Fo"%ROOT%obj\monocypher.obj" "%ROOT%deps\monocypher\monocypher.c" || exit /b 1
cl /nologo /O1 /MT /W4 /WX /Fo"%ROOT%obj\\" "%ROOT%tools\b2sum.cpp" "%ROOT%obj\monocypher-tools.obj" /Fe"%ROOT%obj\b2sum.exe" || exit /b 1
cl /nologo /O1 /MT /W4 /WX /EHsc /std:c++20 /Fo"%ROOT%obj\\" "%ROOT%tools\umbra-sign.cpp" "%ROOT%obj\monocypher-tools.obj" /Fe"%ROOT%obj\umbra-sign.exe" /link advapi32.lib || exit /b 1

set WV2VER=1.0.4370.26
set WV2B2=290892a77140cb9bb868d24f87d4f6f27d299199c042d7eab6dd90ba96cb146f8c0db942a99cccba1588c3f5fa94ead2ac4e89d831a95e806fd9a4dad8bd5b0f
if not exist "%WV2%\include\WebView2.h" (
  echo Downloading the WebView2 SDK %WV2VER% from nuget.org
  "%SystemRoot%\System32\curl.exe" -sSLf -o "%ROOT%obj\webview2.nupkg" "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/%WV2VER%" || exit /b 1
  "%ROOT%obj\b2sum.exe" "%ROOT%obj\webview2.nupkg" %WV2B2% || exit /b 1
  if not exist "%ROOT%deps\webview2" mkdir "%ROOT%deps\webview2"
  "%SystemRoot%\System32\tar.exe" -xf "%ROOT%obj\webview2.nupkg" -C "%ROOT%deps\webview2" || exit /b 1
  del "%ROOT%obj\webview2.nupkg"
)

if not exist "%ROOT%obj\pack" mkdir "%ROOT%obj\pack"
cl /nologo /O1 /MT /W4 /WX /EHsc /utf-8 /DUNICODE /D_UNICODE /Fo"%ROOT%obj\pack.obj" "%ROOT%tools\pack.cpp" /Fe"%ROOT%obj\pack.exe" /link cabinet.lib || exit /b 1
for %%f in (shell newtab insecure vault) do "%ROOT%obj\pack.exe" "%ROOT%ui\%%f.html" "%ROOT%obj\pack\%%f.html.lz" || exit /b 1
for %%f in (wordlist adhosts) do "%ROOT%obj\pack.exe" "%ROOT%data\%%f.txt" "%ROOT%obj\pack\%%f.txt.lz" || exit /b 1

rc /nologo /fo "%ROOT%obj\app.res" "%ROOT%src\app.rc" || exit /b 1
cl /nologo /std:c++20 /O1 /Gw /guard:cf /GL /Gy /EHsc /MT /W4 /WX /permissive- /utf-8 /DUNICODE /D_UNICODE /DNDEBUG ^
   /I"%WV2%\include" /Fo"%ROOT%obj\\" "%ROOT%src\main.cpp" "%ROOT%obj\monocypher.obj" "%ROOT%obj\app.res" ^
   /Fe"%ROOT%bin\Umbra.exe" ^
   /link /LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS /guard:cf /CETCOMPAT /DEPENDENTLOADFLAG:0x800 ^
   /DEBUG /PDB:"%ROOT%obj\Umbra.pdb" /PDBALTPATH:Umbra.pdb ^
   "%WV2%\x64\WebView2LoaderStatic.lib" user32.lib gdi32.lib dwmapi.lib ole32.lib shell32.lib shlwapi.lib crypt32.lib advapi32.lib version.lib wtsapi32.lib winhttp.lib netapi32.lib propsys.lib cabinet.lib || exit /b 1
if exist "%ROOT%bin\tor" rmdir /s /q "%ROOT%bin\tor" 2>nul
echo Built %ROOT%bin\Umbra.exe
