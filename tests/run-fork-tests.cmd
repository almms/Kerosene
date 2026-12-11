@echo off
setlocal EnableExtensions
cd /d "%~dp0\.."
where cl >nul 2>&1
if errorlevel 1 (
  for /f "usebackq delims=" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
    if exist "%%I\VC\Auxiliary\Build\vcvars64.bat" call "%%I\VC\Auxiliary\Build\vcvars64.bat" >nul
  )
)
if not exist build\test mkdir build\test
cl /nologo /std:c++17 /EHsc /MT /utf-8 /W3 /D_CRT_SECURE_NO_WARNINGS /Isdk\vicehook\inc /Isrc /Fobuild\test\ tests\fork_unit_test.cpp src\util.cpp src\i18n.cpp src\ui.cpp src\thumbs.cpp src\jobs.cpp /link user32.lib gdi32.lib /OUT:build\test\fork_unit_test.exe
if errorlevel 1 exit /b 1
build\test\fork_unit_test.exe
exit /b %errorlevel%
