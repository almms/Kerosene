@echo off
rem Kerosene - tests for release\install.bat (the installer in the release zips) and release\update.bat (the updater).
rem
rem   Double-click, or run from a console: tests\installer\run-tests.cmd
rem
rem Everything happens in %TEMP%\kerosene-installer-test: fake zips (small text files that carry the same
rem marker strings as the real Kerosene.asi and ViceHook.dll), fake emulator folders and fake larp folders.
rem LOCALAPPDATA and USERPROFILE point there while the installer runs, and larp, Nerr and Vodka are only
rem searched for there (KEROSENE_LARP_SEARCH: running programs and the Vodka launcher's settings aren't read then), so your real game folders are never touched. Close VIctory, darner, larp, Vodka and MiniXS first
rem (the installer stops when they run).
setlocal EnableExtensions DisableDelayedExpansion
set "HERE=%~dp0"
set "INSTALLER=%HERE%..\..\release\install.bat"
if not "%~1"=="" set "INSTALLER=%~f1"
if not exist "%INSTALLER%" (echo install.bat not found: "%INSTALLER%" & exit /b 1)
rem update.bat: the one beside install.bat.
for %%I in ("%INSTALLER%") do set "UPDATER=%%~dpIupdate.bat"
if not exist "%UPDATER%" (echo update.bat not found: "%UPDATER%" & exit /b 1)
set "ROOT=%TEMP%\kerosene-installer-test"
set /a PASS=0, FAIL=0
set "REAL_LOCAL=%LOCALAPPDATA%"
set "REAL_HOME=%USERPROFILE%"
rem Results go to last-run.log and the installer's own output to last-run-installer.log, beside this file.
set "LOG=%HERE%last-run-installer.log"
set "RESULTS=%HERE%last-run.log"
> "%LOG%" echo Kerosene installer test, installer output
> "%RESULTS%" echo Testing "%INSTALLER%"

echo Testing "%INSTALLER%" and "%UPDATER%"
echo (installer output goes to "%LOG%")
echo.

rem =============================== VIctory / darner zip ===============================

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\victory"
call :run "%ROOT%\zip-vd" /y
call :rc 0 "V1 fresh VIctory: succeeds"
call :same "%ROOT%\zip-vd\mods\Kerosene.asi" "%LOCAL%\victory\mods\Kerosene.asi" "V1 Kerosene.asi installed"
call :same "%ROOT%\zip-vd\mods\ViceHook.dll" "%LOCAL%\victory\mods\ViceHook.dll" "V1 ViceHook.dll installed"
call :same "%ROOT%\zip-vd\mods\Kerosene\banner.png" "%LOCAL%\victory\mods\Kerosene\banner.png" "V1 data folder installed"
call :missing "%LOCAL%\darner" "V1 darner folder not made"
call :missing "%LOCAL%\victory\Kerosene-backup" "V1 no backup when there was nothing to replace"

call :reset
call :zip_vd "%ROOT%\zip-vd"
set "M=%LOCAL%\victory\mods"
mkdir "%M%\Kerosene" "%M%\mods\Kerosene"
call :old_kerosene "%M%\Kerosene.asi"
call :old_kerosene "%M%\Kerosene - Copy.asi"
call :old_kerosene "%M%\mods\Kerosene.asi"
> "%M%\ViceVI.asi" echo [ViceVI] old Vice VI Despawn Previous
> "%M%\OtherMod.asi" echo some other mod, also has a Despawn Previous row
> "%M%\ViceHook.dll" echo no .asi plugins in the ViceHook folder OLD
> "%M%\ViceHook (1).dll" echo no .asi plugins in the ViceHook folder OLD COPY
> "%M%\Other.dll" echo an unrelated dll
> "%M%\Kerosene\settings.ini" echo user=1
> "%M%\Kerosene\banner.png" echo old banner
call :run "%ROOT%\zip-vd" victory /y
call :rc 0 "V2 update with second copies: succeeds"
call :same "%ROOT%\zip-vd\mods\Kerosene.asi" "%M%\Kerosene.asi" "V2 Kerosene.asi replaced"
call :same "%ROOT%\zip-vd\mods\ViceHook.dll" "%M%\ViceHook.dll" "V2 ViceHook.dll replaced"
call :same "%ROOT%\zip-vd\mods\Kerosene\banner.png" "%M%\Kerosene\banner.png" "V2 data file replaced"
call :missing "%M%\Kerosene - Copy.asi" "V2 renamed Kerosene copy moved out"
call :missing "%M%\ViceVI.asi" "V2 Vice VI copy moved out"
call :missing "%M%\ViceHook (1).dll" "V2 ViceHook copy moved out"
call :missing "%M%\mods" "V2 mods\mods moved out"
call :exists "%M%\OtherMod.asi" "V2 another mod's .asi kept"
call :exists "%M%\Other.dll" "V2 an unrelated .dll kept"
call :has "%M%\Kerosene\settings.ini" "user=1" "V2 settings kept"
call :backup_has "%LOCAL%\victory" "Kerosene.asi" "V2 old Kerosene.asi saved"
call :backup_has "%LOCAL%\victory" "Kerosene - Copy.asi" "V2 the copy saved"
call :backup_has "%LOCAL%\victory" "ViceVI.asi" "V2 ViceVI.asi saved"
call :backup_has "%LOCAL%\victory" "ViceHook (1).dll" "V2 the ViceHook copy saved"
call :backup_has "%LOCAL%\victory" "Kerosene\settings.ini" "V2 old data folder saved"
call :only_one_kerosene "%M%" "V2 exactly one Kerosene .asi left"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\victory" "%LOCAL%\darner"
call :run "%ROOT%\zip-vd" /y
call :rc 0 "V3 both found, /y: succeeds"
call :same "%ROOT%\zip-vd\mods\Kerosene.asi" "%LOCAL%\victory\mods\Kerosene.asi" "V3 VIctory installed"
call :same "%ROOT%\zip-vd\mods\Kerosene.asi" "%LOCAL%\darner\mods\Kerosene.asi" "V3 darner installed"

call :reset
call :zip_vd "%ROOT%\zip-vd"
call :run "%ROOT%\zip-vd" /y
call :rc 1 "V4 nothing found, /y: stops"
call :missing "%LOCAL%\victory" "V4 no VIctory folder made"
call :missing "%LOCAL%\darner" "V4 no darner folder made"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\victory" "%LOCAL%\darner"
call :run "%ROOT%\zip-vd" darner /y
call :rc 0 "V5 darner only: succeeds"
call :exists "%LOCAL%\darner\mods\Kerosene.asi" "V5 darner installed"
call :missing "%LOCAL%\victory\mods" "V5 VIctory left alone"

call :reset
call :zip_vd "%ROOT%\zip-vd"
call :run "%ROOT%\zip-vd" larp /y
call :rc 1 "V6 unknown option: stops"

call :reset
mkdir "%ROOT%\zip-empty"
copy /y "%INSTALLER%" "%ROOT%\zip-empty\install.bat" >nul
call :run "%ROOT%\zip-empty" /y
call :rc 1 "V7 run without the zip's files: stops"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\victory\Kerosene-backup\2020-01-01_000001" "%LOCAL%\victory\Kerosene-backup\2020-01-02_000001" "%LOCAL%\victory\Kerosene-backup\2020-01-03_000001" "%LOCAL%\victory\Kerosene-backup\2020-01-04_000001" "%LOCAL%\victory\Kerosene-backup\2020-01-05_000001" "%LOCAL%\victory\Kerosene-backup\keep-me"
mkdir "%LOCAL%\victory\mods\Kerosene"
> "%LOCAL%\victory\mods\Kerosene\settings.ini" echo user=1
call :run "%ROOT%\zip-vd" victory /y
call :rc 0 "V8 with old backups: succeeds"
call :count_dirs "%LOCAL%\victory\Kerosene-backup\20??-??-??_*" 3 "V8 only the newest 3 dated backups kept"
call :exists "%LOCAL%\victory\Kerosene-backup\keep-me" "V8 folders it didn't make are left alone"
call :missing "%LOCAL%\victory\Kerosene-backup\2020-01-01_000001" "V8 the oldest backup removed"

call :reset
mkdir "%LOCAL%\victory\mods"
call :zip_vd "%LOCAL%\victory\mods\Kerosene-test-victory-darner"
call :run "%LOCAL%\victory\mods\Kerosene-test-victory-darner" /y
call :rc 0 "V9 zip extracted inside the mods folder: succeeds"
call :exists "%LOCAL%\victory\mods\Kerosene.asi" "V9 installed into mods"
call :exists "%LOCAL%\victory\mods\Kerosene-test-victory-darner\install.bat" "V9 the extracted zip it ran from is left alone"

call :reset
call :zip_vd "%ROOT%\zip-vd"
call :run "%ROOT%\zip-vd" victory /y
call :rc 0 "V10 VIctory named but no folder yet: makes it and succeeds"
call :exists "%LOCAL%\victory\mods\Kerosene.asi" "V10 installed"
call :run "%ROOT%\zip-vd" victory /y
call :rc 0 "V10 run again: succeeds"
call :only_one_kerosene "%LOCAL%\victory\mods" "V10 still one Kerosene .asi"

rem ===================================== larp zip =====================================

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\Games\larp"
call :run "%ROOT%\zip-larp" "%HOME%\Games\larp" /y
call :rc 0 "L1 larp folder named: succeeds"
call :same "%ROOT%\zip-larp\bin\xinput1_4.dll" "%HOME%\Games\larp\bin\xinput1_4.dll" "L1 loader installed in bin"
call :same "%ROOT%\zip-larp\mods\Kerosene.asi" "%HOME%\Games\larp\mods\Kerosene.asi" "L1 Kerosene.asi in larp\mods"
call :same "%ROOT%\zip-larp\mods\ViceHook.dll" "%HOME%\Games\larp\mods\ViceHook.dll" "L1 ViceHook.dll in larp\mods"
call :exists "%HOME%\Games\larp\bin\larp.exe" "L1 larp.exe untouched"
call :has "%LOCAL%\Kerosene\installer-larp-folder.txt" "Games" "L1 larp folder remembered"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\Desktop\GTA stuff\larp-2026.12.05"
set "KEROSENE_LARP_SEARCH=%HOME%\Desktop;%HOME%\Downloads"
call :run "%ROOT%\zip-larp" /y
call :rc 0 "L2 larp found by searching: succeeds"
call :exists "%HOME%\Desktop\GTA stuff\larp-2026.12.05\mods\Kerosene.asi" "L2 installed where it was found"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\Desktop\larp"
call :fake_larp "%HOME%\Downloads\larp-amd"
set "KEROSENE_LARP_SEARCH=%HOME%\Desktop;%HOME%\Downloads"
call :run "%ROOT%\zip-larp" /y
call :rc 1 "L3 two larp folders found, /y: stops and asks for one"
call :missing "%HOME%\Desktop\larp\mods" "L3 nothing installed in the first"
call :missing "%HOME%\Downloads\larp-amd\mods" "L3 nothing installed in the second"

call :reset
call :fake_larp "%HOME%\larp"
call :zip_larp "%HOME%\larp"
set "KEROSENE_LARP_SEARCH=%ROOT%\nowhere"
call :run "%HOME%\larp" /y
call :rc 0 "L4 zip extracted straight into larp's folder: succeeds"
call :exists "%HOME%\larp\mods\Kerosene.asi" "L4 files in place"
call :exists "%HOME%\larp\bin\larp.exe" "L4 larp.exe untouched"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\larp"
> "%HOME%\larp\bin\xinput1_4.dll" echo another mod's xinput
call :run "%ROOT%\zip-larp" "%HOME%\larp" /y
call :rc 0 "L5 another mod's xinput1_4.dll, /y: succeeds"
call :same "%ROOT%\zip-larp\bin\xinput1_4.dll" "%HOME%\larp\bin\xinput1_4.dll" "L5 loader in place"
call :backup_has "%HOME%\larp" "xinput1_4.dll" "L5 the other xinput1_4.dll saved"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\larp"
call :old_kerosene "%HOME%\larp\bin\Kerosene.asi"
> "%HOME%\larp\ViceHook.dll" echo no .asi plugins in the ViceHook folder OLD
mkdir "%HOME%\larp\mods"
call :old_kerosene "%HOME%\larp\mods\Kerosene (2).asi"
call :run "%ROOT%\zip-larp" "%HOME%\larp\bin" /y
call :rc 0 "L6 bin folder named, files in wrong places: succeeds"
call :missing "%HOME%\larp\bin\Kerosene.asi" "L6 Kerosene.asi moved out of bin"
call :missing "%HOME%\larp\ViceHook.dll" "L6 ViceHook.dll moved out of larp's folder"
call :missing "%HOME%\larp\mods\Kerosene (2).asi" "L6 second copy moved out of mods"
call :exists "%HOME%\larp\mods\Kerosene.asi" "L6 installed in larp\mods"
call :only_one_kerosene "%HOME%\larp\mods" "L6 exactly one Kerosene .asi left"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\Games (x86)\larp & co!"
call :run "%ROOT%\zip-larp" "%HOME%\Games (x86)\larp & co!" /y
call :rc 0 "L7 path with spaces, brackets, an ampersand and a bang: succeeds"
call :exists "%HOME%\Games (x86)\larp & co!\mods\Kerosene.asi" "L7 installed"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\somewhere\deep\down\larp"
call :run "%ROOT%\zip-larp" "%HOME%\somewhere\deep\down\larp" /y
set "KEROSENE_LARP_SEARCH=%ROOT%\nowhere"
call :old_kerosene "%HOME%\somewhere\deep\down\larp\mods\Kerosene.asi"
call :run "%ROOT%\zip-larp" /y
call :rc 0 "L8 second run with no folder named: uses the remembered folder"
call :same "%ROOT%\zip-larp\mods\Kerosene.asi" "%HOME%\somewhere\deep\down\larp\mods\Kerosene.asi" "L8 updated there"

call :reset
call :zip_larp "%ROOT%\zip-larp"
mkdir "%HOME%\notlarp"
call :run "%ROOT%\zip-larp" "%HOME%\notlarp" /y
call :rc 1 "L9 a folder that isn't larp: stops"
call :missing "%HOME%\notlarp\mods" "L9 nothing installed there"

call :reset
call :zip_larp "%ROOT%\zip-larp"
set "KEROSENE_LARP_SEARCH=%ROOT%\nowhere"
call :run "%ROOT%\zip-larp" /y
call :rc 1 "L10 no larp anywhere, /y: stops"

rem ===================================== Nerr (larp zip) =====================================
rem Nerr-Windows-x64\runtime is laid out like larp's folder (bin\larp.exe, mods\ beside it); Nerr Launcher.exe is
rem one folder up. Kerosene goes into runtime, whichever of the two folders is named or found.

call :reset
call :zip_larp "%ROOT%\zip-larp"
set "NR=%HOME%\Desktop\launchers\Nerr-Windows-x64"
call :fake_nerr "%NR%"
call :run "%ROOT%\zip-larp" "%NR%" /y
call :rc 0 "N1 Nerr's folder named: succeeds"
call :same "%ROOT%\zip-larp\bin\xinput1_4.dll" "%NR%\runtime\bin\xinput1_4.dll" "N1 loader in runtime\bin"
call :same "%ROOT%\zip-larp\mods\Kerosene.asi" "%NR%\runtime\mods\Kerosene.asi" "N1 Kerosene.asi in runtime\mods"
call :same "%ROOT%\zip-larp\mods\ViceHook.dll" "%NR%\runtime\mods\ViceHook.dll" "N1 ViceHook.dll in runtime\mods"
call :exists "%NR%\runtime\mods\Kerosene\banner.png" "N1 data folder in runtime\mods"
call :missing "%NR%\mods" "N1 nothing in Nerr's own folder"
call :missing "%NR%\bin" "N1 no bin in Nerr's own folder"
call :exists "%NR%\runtime\mods\Menyoo\dxgi.dll" "N1 Menyoo's parked dxgi.dll untouched"
call :exists "%NR%\runtime\bin\larp.exe" "N1 larp.exe untouched"
call :has "%LOCAL%\Kerosene\installer-larp-folder.txt" "runtime" "N1 runtime folder remembered"

call :reset
call :zip_larp "%ROOT%\zip-larp"
set "NR=%HOME%\Desktop\launchers\Nerr-Windows-x64"
call :fake_nerr "%NR%"
call :run "%ROOT%\zip-larp" "%NR%\runtime" /y
call :rc 0 "N2 Nerr's runtime folder named: succeeds"
call :exists "%NR%\runtime\mods\Kerosene.asi" "N2 installed in runtime\mods"
call :missing "%NR%\runtime\runtime" "N2 no runtime\runtime"

call :reset
call :zip_larp "%ROOT%\zip-larp"
set "NR=%HOME%\Desktop\launchers\Nerr-Windows-x64"
call :fake_nerr "%NR%"
call :run "%ROOT%\zip-larp" "%NR%\runtime\bin" /y
call :rc 0 "N3 Nerr's runtime\bin named: succeeds"
call :exists "%NR%\runtime\mods\Kerosene.asi" "N3 installed in runtime\mods"

call :reset
call :zip_larp "%ROOT%\zip-larp"
set "NR=%HOME%\Desktop\launchers\Nerr-Windows-x64"
call :fake_nerr "%NR%"
set "KEROSENE_LARP_SEARCH=%HOME%\Desktop;%HOME%\Downloads"
call :run "%ROOT%\zip-larp" /y
call :rc 0 "N4 Nerr found by searching: succeeds"
call :exists "%NR%\runtime\mods\Kerosene.asi" "N4 installed in runtime\mods"
call :missing "%NR%\mods" "N4 nothing in Nerr's own folder"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_nerr "%HOME%\Desktop\launchers\Nerr-Windows-x64"
call :fake_larp "%HOME%\Desktop\launchers\larp"
set "KEROSENE_LARP_SEARCH=%HOME%\Desktop"
call :run "%ROOT%\zip-larp" /y
call :rc 1 "N5 Nerr and larp both found, /y: stops and asks for one"
call :missing "%HOME%\Desktop\launchers\Nerr-Windows-x64\runtime\mods\Kerosene.asi" "N5 nothing installed in Nerr"
call :missing "%HOME%\Desktop\launchers\larp\mods" "N5 nothing installed in larp"

call :reset
set "NR=%HOME%\Nerr-Windows-x64"
call :fake_nerr "%NR%"
call :zip_larp "%NR%"
call :run "%NR%" /y
call :rc 0 "N6 zip extracted into Nerr's own folder: succeeds"
call :same "%NR%\mods\Kerosene.asi" "%NR%\runtime\mods\Kerosene.asi" "N6 Kerosene.asi in runtime\mods"
call :same "%NR%\bin\xinput1_4.dll" "%NR%\runtime\bin\xinput1_4.dll" "N6 loader in runtime\bin"
call :exists "%NR%\mods\Kerosene.asi" "N6 the zip's own files left where they are"

call :reset
call :zip_larp "%ROOT%\zip-larp"
set "NR=%HOME%\Nerr-Windows-x64"
call :fake_nerr "%NR%"
mkdir "%NR%\mods\Kerosene" "%NR%\bin"
call :old_kerosene "%NR%\mods\Kerosene.asi"
> "%NR%\mods\ViceHook.dll" echo no .asi plugins in the ViceHook folder OLD
> "%NR%\mods\Kerosene\settings.ini" echo user=1
copy /y "%ROOT%\zip-larp\bin\xinput1_4.dll" "%NR%\bin\xinput1_4.dll" >nul
call :run "%ROOT%\zip-larp" "%NR%" /y
call :rc 0 "N7 copies in Nerr's own folder: succeeds"
call :exists "%NR%\runtime\mods\Kerosene.asi" "N7 installed in runtime\mods"
call :missing "%NR%\mods\Kerosene.asi" "N7 Kerosene.asi moved out of Nerr's own folder"
call :missing "%NR%\mods\ViceHook.dll" "N7 ViceHook.dll moved out of Nerr's own folder"
call :missing "%NR%\mods\Kerosene" "N7 data folder moved out of Nerr's own folder"
call :missing "%NR%\bin\xinput1_4.dll" "N7 loader moved out of Nerr's own folder"
call :backup_has "%NR%\runtime" "Kerosene.asi" "N7 the moved Kerosene.asi saved"
call :exists "%NR%\runtime\mods\Menyoo\dxgi.dll" "N7 Menyoo untouched"

call :reset
call :zip_larp "%ROOT%\zip-larp"
set "NR=%HOME%\Nerr-Windows-x64"
call :fake_nerr "%NR%"
> "%NR%\runtime\bin\xinput1_4.dll" echo another mod's xinput
call :run "%ROOT%\zip-larp" "%NR%" /y
call :rc 0 "N8 Nerr with another mod's xinput1_4.dll, /y: succeeds"
call :same "%ROOT%\zip-larp\bin\xinput1_4.dll" "%NR%\runtime\bin\xinput1_4.dll" "N8 loader in place"
call :backup_has "%NR%\runtime" "xinput1_4.dll" "N8 the other xinput1_4.dll saved"

call :reset
call :zip_larp "%ROOT%\zip-larp"
set "NR=%HOME%\Nerr-Windows-x64"
mkdir "%NR%\runtime"
> "%NR%\Nerr Launcher.exe" echo fake
call :run "%ROOT%\zip-larp" "%NR%" /y
call :rc 1 "N9 Nerr folder without runtime\bin\larp.exe: stops"
call :missing "%NR%\runtime\mods" "N9 nothing installed"

rem ===================================== Vodka (larp zip) =====================================
rem Vodka (skuza's fork of larp) has no bin folder: the larp zip's bin\xinput1_4.dll goes beside vodka.exe, mods\
rem next to it. Vodka's own files (vodka.exe, vodka-launcher.exe, licenses\, CHANGELOG.md) are never touched.

call :reset
call :zip_larp "%ROOT%\zip-larp"
set "VK=%HOME%\Desktop\launchers\vodka"
call :fake_vodka "%VK%"
call :run "%ROOT%\zip-larp" "%VK%" /y
call :rc 0 "K1 Vodka folder named: succeeds"
call :same "%ROOT%\zip-larp\bin\xinput1_4.dll" "%VK%\xinput1_4.dll" "K1 loader beside vodka.exe"
call :same "%ROOT%\zip-larp\mods\Kerosene.asi" "%VK%\mods\Kerosene.asi" "K1 Kerosene.asi in vodka\mods"
call :same "%ROOT%\zip-larp\mods\ViceHook.dll" "%VK%\mods\ViceHook.dll" "K1 ViceHook.dll in vodka\mods"
call :exists "%VK%\mods\Kerosene\banner.png" "K1 data folder in vodka\mods"
call :missing "%VK%\bin" "K1 no bin folder made in Vodka"
call :has "%VK%\vodka.exe" "fake vodka" "K1 vodka.exe untouched"
call :has "%VK%\CHANGELOG.md" "vodka changelog" "K1 Vodka's CHANGELOG.md untouched"
call :has "%VK%\licenses\vodka-license.txt" "vodka licence" "K1 Vodka's licenses untouched"
call :missing "%VK%\licenses\Kerosene-LICENSE.txt" "K1 nothing added to Vodka's licenses"
call :missing "%VK%\Kerosene-backup" "K1 no backup when there was nothing to replace"
call :has "%LOCAL%\Kerosene\installer-vodka-folder.txt" "vodka" "K1 Vodka folder remembered"
call :missing "%LOCAL%\Kerosene\installer-larp-folder.txt" "K1 not remembered as a larp folder"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_vodka "%HOME%\Desktop\launchers\vodka"
set "KEROSENE_LARP_SEARCH=%HOME%\Desktop;%HOME%\Downloads"
call :run "%ROOT%\zip-larp" /y
call :rc 0 "K2 Vodka found by searching: succeeds"
call :exists "%HOME%\Desktop\launchers\vodka\mods\Kerosene.asi" "K2 installed where it was found"
call :exists "%HOME%\Desktop\launchers\vodka\xinput1_4.dll" "K2 loader beside vodka.exe"
call :missing "%HOME%\Desktop\launchers\vodka\bin" "K2 no bin folder made in Vodka"

call :reset
call :fake_vodka "%HOME%\vodka"
call :zip_larp "%HOME%\vodka"
call :run "%HOME%\vodka" /y
call :rc 0 "K3 zip extracted straight into Vodka's folder: succeeds"
call :same "%HOME%\vodka\bin\xinput1_4.dll" "%HOME%\vodka\xinput1_4.dll" "K3 loader copied beside vodka.exe"
call :exists "%HOME%\vodka\mods\Kerosene.asi" "K3 files in place"
call :has "%HOME%\vodka\vodka.exe" "fake vodka" "K3 vodka.exe untouched"

call :reset
call :fake_vodka "%HOME%\vodka"
call :zip_larp "%HOME%\vodka\Kerosene-test-larp"
call :run "%HOME%\vodka\Kerosene-test-larp" /y
call :rc 0 "K4 zip extracted into a folder inside Vodka's: succeeds"
call :same "%HOME%\vodka\Kerosene-test-larp\bin\xinput1_4.dll" "%HOME%\vodka\xinput1_4.dll" "K4 loader beside vodka.exe"
call :exists "%HOME%\vodka\mods\Kerosene.asi" "K4 installed in vodka\mods"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_vodka "%HOME%\vodka"
> "%HOME%\vodka\xinput1_4.dll" echo another mod's xinput
call :run "%ROOT%\zip-larp" "%HOME%\vodka" /y
call :rc 0 "K5 another mod's xinput1_4.dll, /y: succeeds"
call :same "%ROOT%\zip-larp\bin\xinput1_4.dll" "%HOME%\vodka\xinput1_4.dll" "K5 loader in place"
call :backup_has "%HOME%\vodka" "xinput1_4.dll" "K5 the other xinput1_4.dll saved"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_vodka "%HOME%\vodka"
call :run "%ROOT%\zip-larp" "%HOME%\vodka\vodka.exe" /y
call :rc 0 "K6 vodka.exe itself named (dragged): succeeds"
call :exists "%HOME%\vodka\mods\Kerosene.asi" "K6 installed beside vodka.exe"
call :exists "%HOME%\vodka\xinput1_4.dll" "K6 loader beside vodka.exe"

call :reset
call :zip_larp "%ROOT%\zip-larp"
mkdir "%HOME%\Games\GTA6\bin"
> "%HOME%\Games\GTA6\bin\vodka.exe" echo fake vodka
call :run "%ROOT%\zip-larp" "%HOME%\Games\GTA6" /y
call :rc 0 "K7 folder with bin\vodka.exe named: succeeds"
call :exists "%HOME%\Games\GTA6\bin\xinput1_4.dll" "K7 loader beside bin\vodka.exe"
call :exists "%HOME%\Games\GTA6\bin\mods\Kerosene.asi" "K7 installed in bin\mods"
call :missing "%HOME%\Games\GTA6\mods" "K7 nothing in the folder above"

call :reset
call :zip_larp "%ROOT%\zip-larp"
mkdir "%HOME%\vodka-old"
> "%HOME%\vodka-old\larp.exe" echo fake older vodka
> "%HOME%\vodka-old\vodka-launcher.exe" echo fake launcher
call :run "%ROOT%\zip-larp" "%HOME%\vodka-old" /y
call :rc 0 "K8 older Vodka (larp.exe beside vodka-launcher.exe): succeeds"
call :exists "%HOME%\vodka-old\xinput1_4.dll" "K8 loader beside larp.exe"
call :exists "%HOME%\vodka-old\mods\Kerosene.asi" "K8 installed in its mods"
call :missing "%HOME%\vodka-old\bin" "K8 no bin folder made"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_vodka "%HOME%\Desktop\launchers\vodka"
call :fake_larp "%HOME%\Desktop\launchers\larp"
set "KEROSENE_LARP_SEARCH=%HOME%\Desktop"
call :run "%ROOT%\zip-larp" /y
call :rc 1 "K9 Vodka and larp both found, /y: stops and asks for one"
call :missing "%HOME%\Desktop\launchers\vodka\mods" "K9 nothing installed in Vodka"
call :missing "%HOME%\Desktop\launchers\vodka\xinput1_4.dll" "K9 no loader in Vodka"
call :missing "%HOME%\Desktop\launchers\larp\mods" "K9 nothing installed in larp"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_vodka "%HOME%\Desktop\launchers\vodka"
call :fake_larp "%HOME%\Desktop\launchers\larp"
call :run "%ROOT%\zip-larp" "%HOME%\Desktop\launchers\larp" /y
call :rc 0 "K10 larp named with Vodka beside it: succeeds"
call :exists "%HOME%\Desktop\launchers\larp\mods\Kerosene.asi" "K10 installed in larp"
call :exists "%HOME%\Desktop\launchers\larp\bin\xinput1_4.dll" "K10 larp's loader in bin"
call :missing "%HOME%\Desktop\launchers\vodka\mods" "K10 Vodka untouched"
call :missing "%HOME%\Desktop\launchers\vodka\xinput1_4.dll" "K10 no loader in Vodka"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_vodka "%HOME%\Desktop\launchers\vodka"
call :fake_nerr "%HOME%\Desktop\launchers\Nerr-Windows-x64"
set "KEROSENE_LARP_SEARCH=%HOME%\Desktop"
call :run "%ROOT%\zip-larp" /y
call :rc 1 "K11 Vodka and Nerr both found, /y: stops and asks for one"
call :missing "%HOME%\Desktop\launchers\vodka\mods" "K11 nothing installed in Vodka"
call :missing "%HOME%\Desktop\launchers\Nerr-Windows-x64\runtime\mods\Kerosene.asi" "K11 nothing installed in Nerr"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_vodka "%HOME%\somewhere\deep\vodka"
call :run "%ROOT%\zip-larp" "%HOME%\somewhere\deep\vodka" /y
call :old_kerosene "%HOME%\somewhere\deep\vodka\mods\Kerosene.asi"
call :run "%ROOT%\zip-larp" /y
call :rc 0 "K12 second run with no folder named: uses the remembered Vodka folder"
call :same "%ROOT%\zip-larp\mods\Kerosene.asi" "%HOME%\somewhere\deep\vodka\mods\Kerosene.asi" "K12 updated there"
call :only_one_kerosene "%HOME%\somewhere\deep\vodka\mods" "K12 still one Kerosene .asi"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_vodka "%HOME%\Games (x86)\vodka & co!"
call :run "%ROOT%\zip-larp" "%HOME%\Games (x86)\vodka & co!" /y
call :rc 0 "K13 path with spaces, brackets, an ampersand and a bang: succeeds"
call :exists "%HOME%\Games (x86)\vodka & co!\mods\Kerosene.asi" "K13 installed"
call :exists "%HOME%\Games (x86)\vodka & co!\xinput1_4.dll" "K13 loader installed"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_vodka "%HOME%\mods-user\vodka"
mkdir "%HOME%\mods-user\mods"
> "%HOME%\mods-user\mods\ViceHook.dll" echo no .asi plugins in the ViceHook folder SOMEONE ELSE'S
call :run "%ROOT%\zip-larp" "%HOME%\mods-user\vodka" /y
call :rc 0 "K14 a mods\ViceHook.dll one folder up: succeeds"
call :exists "%HOME%\mods-user\vodka\mods\Kerosene.asi" "K14 installed in vodka\mods"
call :exists "%HOME%\mods-user\mods\ViceHook.dll" "K14 the one above is left alone"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_vodka "%HOME%\vodka"
mkdir "%HOME%\vodka\mods\Kerosene"
call :old_kerosene "%HOME%\vodka\mods\Kerosene.asi"
call :old_kerosene "%HOME%\vodka\mods\Kerosene - Copy.asi"
> "%HOME%\vodka\mods\Kerosene\settings.ini" echo user=1
copy /y "%ROOT%\zip-larp\bin\xinput1_4.dll" "%HOME%\vodka\xinput1_4.dll" >nul
call :run "%ROOT%\zip-larp" "%HOME%\vodka" /y
call :rc 0 "K15 update over an older install: succeeds"
call :same "%ROOT%\zip-larp\mods\Kerosene.asi" "%HOME%\vodka\mods\Kerosene.asi" "K15 Kerosene.asi replaced"
call :missing "%HOME%\vodka\mods\Kerosene - Copy.asi" "K15 second copy moved out"
call :has "%HOME%\vodka\mods\Kerosene\settings.ini" "user=1" "K15 settings kept"
call :backup_has "%HOME%\vodka" "Kerosene.asi" "K15 old Kerosene.asi saved"
call :only_one_kerosene "%HOME%\vodka\mods" "K15 exactly one Kerosene .asi left"

call :reset
call :zip_vd "%ROOT%\zip-vd"
call :fake_vodka "%HOME%\vodka"
call :run "%ROOT%\zip-vd" vodka /y
call :rc 1 "K16 VIctory/darner zip asked for Vodka: stops"
call :missing "%HOME%\vodka\mods" "K16 nothing installed in Vodka"

rem ===================================== MiniXS =====================================
rem MiniXS (a fork of larp) loads the mods in %LOCALAPPDATA%\larp\mods itself: Kerosene, ViceHook and the data folder
rem go there, with no loader. Either zip can do it with "minixs"; the larp zip also finds it when that folder exists.

call :reset
call :zip_larp "%ROOT%\zip-larp"
mkdir "%LOCAL%\larp\mods" "%LOCAL%\larp\cache"
call :run "%ROOT%\zip-larp" /y
call :rc 0 "M1 larp zip, MiniXS's mods folder there: found and installed"
call :same "%ROOT%\zip-larp\mods\Kerosene.asi" "%LOCAL%\larp\mods\Kerosene.asi" "M1 Kerosene.asi in larp\mods"
call :same "%ROOT%\zip-larp\mods\ViceHook.dll" "%LOCAL%\larp\mods\ViceHook.dll" "M1 ViceHook.dll in larp\mods"
call :same "%ROOT%\zip-larp\mods\Kerosene\banner.png" "%LOCAL%\larp\mods\Kerosene\banner.png" "M1 data folder in larp\mods"
call :missing "%LOCAL%\larp\mods\xinput1_4.dll" "M1 no loader in larp\mods"
call :missing "%LOCAL%\larp\bin" "M1 no bin folder made"
call :exists "%LOCAL%\larp\cache" "M1 MiniXS's cache left alone"

call :reset
call :zip_vd "%ROOT%\zip-vd"
call :run "%ROOT%\zip-vd" minixs /y
call :rc 0 "M2 VIctory/darner zip, minixs named, no folder yet: makes it and succeeds"
call :exists "%LOCAL%\larp\mods\Kerosene.asi" "M2 installed in larp\mods"
call :missing "%LOCAL%\victory" "M2 VIctory left alone"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\Desktop\larp"
mkdir "%LOCAL%\larp\mods"
set "KEROSENE_LARP_SEARCH=%HOME%\Desktop"
call :run "%ROOT%\zip-larp" /y
call :rc 1 "M3 a larp folder and MiniXS, /y: stops and asks for one"
call :missing "%LOCAL%\larp\mods\Kerosene.asi" "M3 nothing installed for MiniXS"
call :missing "%HOME%\Desktop\larp\mods" "M3 nothing installed in larp"

call :reset
call :zip_larp "%ROOT%\zip-larp"
mkdir "%LOCAL%\larp\mods\Kerosene"
call :old_kerosene "%LOCAL%\larp\mods\Kerosene.asi"
call :old_kerosene "%LOCAL%\larp\mods\Kerosene (old).asi"
> "%LOCAL%\larp\mods\ViceHook - Copy.dll" echo no .asi plugins in the ViceHook folder OLD COPY
> "%LOCAL%\larp\mods\Kerosene\settings.ini" echo user=1
call :run "%ROOT%\zip-larp" "%LOCAL%\larp\mods" /y
call :rc 0 "M4 update, larp\mods named: succeeds"
call :same "%ROOT%\zip-larp\mods\Kerosene.asi" "%LOCAL%\larp\mods\Kerosene.asi" "M4 Kerosene.asi replaced"
call :missing "%LOCAL%\larp\mods\Kerosene (old).asi" "M4 second copy moved out"
call :missing "%LOCAL%\larp\mods\ViceHook - Copy.dll" "M4 ViceHook copy moved out"
call :has "%LOCAL%\larp\mods\Kerosene\settings.ini" "user=1" "M4 settings kept"
call :backup_has "%LOCAL%\larp" "Kerosene.asi" "M4 old Kerosene.asi saved in larp\Kerosene-backup"
call :only_one_kerosene "%LOCAL%\larp\mods" "M4 exactly one Kerosene .asi left"

call :reset
call :zip_larp "%ROOT%\zip-larp"
mkdir "%HOME%\Games\GTA6"
> "%HOME%\Games\GTA6\MiniXS.exe" echo fake MiniXS
> "%HOME%\Games\GTA6\game_scarlett_master.exe" echo fake game
call :run "%ROOT%\zip-larp" "%HOME%\Games\GTA6" /y
call :rc 0 "M5 the folder with MiniXS.exe named: succeeds"
call :exists "%LOCAL%\larp\mods\Kerosene.asi" "M5 installed in larp\mods"
call :missing "%HOME%\Games\GTA6\mods" "M5 nothing put beside the game"
call :missing "%HOME%\Games\GTA6\xinput1_4.dll" "M5 no loader beside MiniXS.exe"

call :reset
call :zip_larp "%ROOT%\zip-larp"
mkdir "%LOCAL%\larp\cache"
call :run "%ROOT%\zip-larp" /y
call :rc 1 "M6 larp's cache only (no mods folder), /y: not taken for MiniXS"
call :missing "%LOCAL%\larp\mods" "M6 no mods folder made"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\larp"
call :run "%ROOT%\zip-larp" "%HOME%\larp" /y
call :rc 0 "M7 plain larp still installs as before"
call :exists "%HOME%\larp\bin\xinput1_4.dll" "M7 loader in larp\bin"
call :missing "%LOCAL%\larp\mods" "M7 MiniXS's folder not made"

rem ===================================== SDL 3 (larp zip) =====================================
rem sdl3\SDL3.dll goes where the layer loads it from only when there is none there; a layer's own is never replaced.

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\larp"
call :run "%ROOT%\zip-larp" "%HOME%\larp" /y
call :rc 0 "S1 larp without SDL3.dll: succeeds"
call :same "%ROOT%\zip-larp\sdl3\SDL3.dll" "%HOME%\larp\bin\SDL3.dll" "S1 SDL3.dll put in larp\bin"
call :missing "%HOME%\larp\SDL3.dll" "S1 not in larp's own folder"
call :missing "%HOME%\larp\Kerosene-backup" "S1 nothing replaced, no backup"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\larp-amd"
> "%HOME%\larp-amd\bin\SDL3.dll" echo the layer's own SDL3
call :run "%ROOT%\zip-larp" "%HOME%\larp-amd" /y
call :rc 0 "S2 larp with its own SDL3.dll: succeeds"
call :has "%HOME%\larp-amd\bin\SDL3.dll" "the layer's own SDL3" "S2 the layer's own SDL3.dll kept"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_vodka "%HOME%\vodka"
call :run "%ROOT%\zip-larp" "%HOME%\vodka" /y
call :rc 0 "S3 Vodka without SDL3.dll: succeeds"
call :same "%ROOT%\zip-larp\sdl3\SDL3.dll" "%HOME%\vodka\SDL3.dll" "S3 SDL3.dll beside vodka.exe"
call :missing "%HOME%\vodka\bin" "S3 no bin folder made in Vodka"

call :reset
call :zip_larp "%ROOT%\zip-larp"
set "NR=%HOME%\Nerr-Windows-x64"
call :fake_nerr "%NR%"
> "%NR%\runtime\bin\SDL3.dll" echo Nerr's own SDL3
call :run "%ROOT%\zip-larp" "%NR%" /y
call :rc 0 "S4 Nerr with its own SDL3.dll: succeeds"
call :has "%NR%\runtime\bin\SDL3.dll" "Nerr's own SDL3" "S4 Nerr's SDL3.dll kept"
call :missing "%NR%\bin\SDL3.dll" "S4 nothing in Nerr's own folder"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :run "%ROOT%\zip-larp" minixs /y
call :rc 0 "S5 MiniXS: succeeds"
call :missing "%LOCAL%\larp\mods\SDL3.dll" "S5 no SDL3.dll in MiniXS's mods folder"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\victory"
call :run "%ROOT%\zip-vd" /y
call :rc 0 "S6 VIctory/darner zip: succeeds"
call :missing "%LOCAL%\victory\mods\SDL3.dll" "S6 no SDL3.dll for VIctory"

rem ============================ darner: DARNER_MODS=1 (#60) ============================
rem darner v2026.12.08.01 and newer load the mods folder only with DARNER_MODS=1 in darner-settings.txt, in darner's
rem home (%LOCALAPPDATA%\darner, the folder picked in its F1 menu, or DARNER_HOME), wherever darner.exe is.

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\darner"
call :run "%ROOT%\zip-vd" darner /y
call :rc 0 "D1 darner without darner-settings.txt: succeeds"
call :lines "%LOCAL%\darner\darner-settings.txt" "DARNER_MODS=1$" 1 "D1 darner-settings.txt made with DARNER_MODS=1"
call :lines "%LOCAL%\darner\darner-settings.txt" "DARNER_MENU_SETTINGS_VERSION=3$" 1 "D1 and the settings version (no one-time reset takes the line out)"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\darner"
> "%LOCAL%\darner\darner-settings.txt" echo DARNER_ADAPTER=RTX 4080
>> "%LOCAL%\darner\darner-settings.txt" echo DARNER_DUALSENSE=1
call :run "%ROOT%\zip-vd" darner /y
call :rc 0 "D2 darner settings without the line: succeeds"
call :lines "%LOCAL%\darner\darner-settings.txt" "DARNER_MODS=1$" 1 "D2 DARNER_MODS=1 added"
call :lines "%LOCAL%\darner\darner-settings.txt" "DARNER_ADAPTER=RTX 4080$" 1 "D2 the other lines kept (1)"
call :lines "%LOCAL%\darner\darner-settings.txt" "DARNER_DUALSENSE=1$" 1 "D2 the other lines kept (2)"
call :lines "%LOCAL%\darner\darner-settings.txt" "." 3 "D2 nothing else added"
call :backup_has "%LOCAL%\darner" "darner-settings.txt" "D2 the old darner-settings.txt saved"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\darner"
> "%LOCAL%\darner\darner-settings.txt" echo DARNER_MODS=0
>> "%LOCAL%\darner\darner-settings.txt" echo DARNER_FRAMEGEN=1
>> "%LOCAL%\darner\darner-settings.txt" echo  darner_mods = 0
call :run "%ROOT%\zip-vd" darner /y
call :rc 0 "D3 darner with DARNER_MODS=0: succeeds"
call :lines "%LOCAL%\darner\darner-settings.txt" " *DARNER_MODS" 1 "D3 one DARNER_MODS line left"
call :lines "%LOCAL%\darner\darner-settings.txt" "DARNER_MODS=1$" 1 "D3 and it is 1"
call :lines "%LOCAL%\darner\darner-settings.txt" "DARNER_FRAMEGEN=1$" 1 "D3 the other line kept"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\darner"
> "%LOCAL%\darner\darner-settings.txt" echo DARNER_MODS=1
>> "%LOCAL%\darner\darner-settings.txt" echo DARNER_FRAMEGEN=1
copy /y "%LOCAL%\darner\darner-settings.txt" "%ROOT%\settings-before.txt" >nul
call :run "%ROOT%\zip-vd" darner /y
call :rc 0 "D4 darner with DARNER_MODS=1 already: succeeds"
call :same "%ROOT%\settings-before.txt" "%LOCAL%\darner\darner-settings.txt" "D4 darner-settings.txt left as it was"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%HOME%\Darner Data"
set "T_DARNER_HOME=%HOME%\Darner Data"
call :run "%ROOT%\zip-vd" darner /y
call :rc 0 "D5 darner with DARNER_HOME: succeeds"
call :exists "%HOME%\Darner Data\mods\Kerosene.asi" "D5 installed into DARNER_HOME\mods"
call :lines "%HOME%\Darner Data\darner-settings.txt" "DARNER_MODS=1$" 1 "D5 DARNER_MODS=1 in DARNER_HOME's darner-settings.txt"
call :missing "%LOCAL%\darner" "D5 nothing in the default darner folder"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\victory"
call :run "%ROOT%\zip-vd" victory /y
call :rc 0 "D6 VIctory only: succeeds"
call :missing "%LOCAL%\victory\darner-settings.txt" "D6 no darner-settings.txt for VIctory"
call :missing "%LOCAL%\darner" "D6 no darner folder made"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\darner" "%HOME%\Picked Darner"
> "%LOCAL%\darner\folders.txt" echo # The folders picked in F1 (TOOLS). Empty: the default.
>> "%LOCAL%\darner\folders.txt" echo DARNER_HOME=%HOME%\Picked Darner
>> "%LOCAL%\darner\folders.txt" echo DARNER_CACHE_DIR=
call :run "%ROOT%\zip-vd" darner /y
call :rc 0 "D7 darner folder picked in its F1 menu: succeeds"
call :exists "%HOME%\Picked Darner\mods\Kerosene.asi" "D7 installed into the picked folder's mods"
call :lines "%HOME%\Picked Darner\darner-settings.txt" "DARNER_MODS=1$" 1 "D7 DARNER_MODS=1 in the picked folder's darner-settings.txt"
call :missing "%LOCAL%\darner\mods" "D7 nothing in the default folder's mods"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\darner"
> "%LOCAL%\darner\darner-settings.txt" echo # Saved by the F1 menu; applied over the play settings at every start (an empty value: unset).
>> "%LOCAL%\darner\darner-settings.txt" echo DARNER_NO_MODS=1
>> "%LOCAL%\darner\darner-settings.txt" echo DARNER_MENU_DLSS=quality
call :run "%ROOT%\zip-vd" darner /y
call :rc 0 "D8 darner with DARNER_NO_MODS=1: succeeds"
call :lines "%LOCAL%\darner\darner-settings.txt" "DARNER_NO_MODS" 0 "D8 DARNER_NO_MODS taken out"
call :lines "%LOCAL%\darner\darner-settings.txt" "DARNER_MODS=1$" 1 "D8 DARNER_MODS=1 in"
call :lines "%LOCAL%\darner\darner-settings.txt" "# Saved by the F1 menu" 1 "D8 the menu's comment line kept"
call :lines "%LOCAL%\darner\darner-settings.txt" "DARNER_MENU_DLSS=quality$" 1 "D8 the menu's setting kept"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%HOME%\Games\GTA6.Xbox.v1.0.2.1"
> "%HOME%\Games\GTA6.Xbox.v1.0.2.1\darner.exe" echo fake darner
> "%HOME%\Games\GTA6.Xbox.v1.0.2.1\game_scarlett_master.exe" echo fake game
call :run "%ROOT%\zip-vd" "%HOME%\Games\GTA6.Xbox.v1.0.2.1" /y
call :rc 0 "D9 the game's folder with darner.exe given: succeeds"
call :exists "%LOCAL%\darner\mods\Kerosene.asi" "D9 installed into darner's home, where darner.exe loads mods from"
call :lines "%LOCAL%\darner\darner-settings.txt" "DARNER_MODS=1$" 1 "D9 DARNER_MODS=1 in darner's home"
call :missing "%HOME%\Games\GTA6.Xbox.v1.0.2.1\darner-settings.txt" "D9 nothing written into the game's folder"
call :missing "%HOME%\Games\GTA6.Xbox.v1.0.2.1\mods" "D9 no mods folder in the game's folder"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%LOCAL%\darner" "%HOME%\launchers\darner"
> "%HOME%\launchers\darner\.darner-root" echo This marker file identifies the root of the Darner source tree.
> "%HOME%\launchers\darner\Play-Darner.cmd" echo fake
> "%HOME%\launchers\darner\darner-settings.txt" echo DARNER_MENU_DLSS=quality
call :run "%ROOT%\zip-vd" "%HOME%\launchers\darner" /y
call :rc 0 "D10 darner's source / script folder given: succeeds"
call :exists "%LOCAL%\darner\mods\Kerosene.asi" "D10 installed into darner's home"
call :lines "%LOCAL%\darner\darner-settings.txt" "DARNER_MODS=1$" 1 "D10 DARNER_MODS=1 in darner's home"
call :lines "%HOME%\launchers\darner\darner-settings.txt" "DARNER_MODS=1$" 1 "D10 and in the script folder's own darner-settings.txt"
call :lines "%HOME%\launchers\darner\darner-settings.txt" "DARNER_MENU_DLSS=quality$" 1 "D10 its other line kept"
call :missing "%HOME%\launchers\darner\mods" "D10 no mods folder in the script folder"

rem ======================= a folder given (what [2] "paste the folder" does) =======================
rem install.bat "<folder>" goes the same way as a folder pasted after choosing [2] when double-clicked.

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%HOME%\VIctory"
> "%HOME%\VIctory\victory.exe" echo fake victory
call :run "%ROOT%\zip-vd" "%HOME%\VIctory" /y
call :rc 0 "P1 VIctory's folder given: succeeds"
call :exists "%LOCAL%\victory\mods\Kerosene.asi" "P1 installed into VIctory's mods folder"
call :missing "%HOME%\VIctory\mods" "P1 nothing in the folder given"
call :missing "%LOCAL%\darner" "P1 darner left alone"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%HOME%\launchers\OceanDrive"
> "%HOME%\launchers\OceanDrive\OceanDrive.exe" echo fake ocean drive
call :run "%ROOT%\zip-vd" "%HOME%\launchers\OceanDrive" /y
call :rc 0 "P2 Ocean Drive's folder given: succeeds"
call :exists "%LOCAL%\victory\mods\Kerosene.asi" "P2 installed into VIctory's mods folder (Ocean Drive loads it)"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%HOME%\My Emulator\mods"
> "%HOME%\My Emulator\mods\Other.dll" echo another mod
call :run "%ROOT%\zip-vd" "%HOME%\My Emulator\mods" /y
call :rc 0 "P3 a mods folder given: succeeds"
call :same "%ROOT%\zip-vd\mods\Kerosene.asi" "%HOME%\My Emulator\mods\Kerosene.asi" "P3 installed into that mods folder"
call :exists "%HOME%\My Emulator\mods\Other.dll" "P3 what was there kept"
call :missing "%LOCAL%\victory" "P3 VIctory left alone"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%HOME%\Darner Data"
> "%HOME%\Darner Data\darner-settings.txt" echo DARNER_MENU_DLSS=quality
call :run "%ROOT%\zip-vd" "%HOME%\Darner Data" /y
call :rc 0 "P4 a darner home elsewhere given: succeeds"
call :exists "%HOME%\Darner Data\mods\Kerosene.asi" "P4 installed into its mods folder"
call :lines "%HOME%\Darner Data\darner-settings.txt" "DARNER_MODS=1$" 1 "P4 DARNER_MODS=1 in its darner-settings.txt"
call :missing "%LOCAL%\darner" "P4 nothing in the default darner folder"

call :reset
call :zip_vd "%ROOT%\zip-vd"
call :fake_larp "%HOME%\larp"
call :run "%ROOT%\zip-vd" "%HOME%\larp" /y
call :rc 1 "P5 larp's folder given to the VIctory / darner zip: stops (the larp zip is for it)"
call :missing "%HOME%\larp\mods" "P5 nothing installed there"

rem The file you start the game with, dragged onto the window (or given): the folder it is in.
call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\Games\LarpCity\Larp"
call :run "%ROOT%\zip-larp" "%HOME%\Games\LarpCity\Larp\series-x.cmd" /y
call :rc 0 "P9 larp's series-x.cmd given: succeeds"
call :exists "%HOME%\Games\LarpCity\Larp\mods\Kerosene.asi" "P9 installed into that larp's folder"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\larp"
call :run "%ROOT%\zip-larp" "%HOME%\larp\bin\larp.exe" /y
call :rc 0 "P10 bin\larp.exe given: succeeds"
call :exists "%HOME%\larp\mods\Kerosene.asi" "P10 installed into larp's folder, not bin"
call :missing "%HOME%\larp\bin\mods" "P10 nothing in bin"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_vodka "%HOME%\vodka"
call :run "%ROOT%\zip-larp" "%HOME%\vodka\vodka-launcher.exe" /y
call :rc 0 "P11 Vodka's launcher given: succeeds"
call :exists "%HOME%\vodka\mods\Kerosene.asi" "P11 installed into Vodka's folder"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_nerr "%HOME%\Nerr-Windows-x64"
call :run "%ROOT%\zip-larp" "%HOME%\Nerr-Windows-x64\Nerr Launcher.exe" /y
call :rc 0 "P12 Nerr Launcher.exe given: succeeds"
call :exists "%HOME%\Nerr-Windows-x64\runtime\mods\Kerosene.asi" "P12 installed into Nerr's runtime folder"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_larp "%HOME%\dilih"
> "%HOME%\dilih\larp-launcher.exe" echo fake larp-dilih launcher
call :run "%ROOT%\zip-larp" "%HOME%\dilih\larp-launcher.exe" /y
call :rc 0 "P13 larp-dilih's larp-launcher.exe given: succeeds"
call :exists "%HOME%\dilih\mods\Kerosene.asi" "P13 installed into larp-dilih's folder"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%HOME%\launchers\OceanDrive"
> "%HOME%\launchers\OceanDrive\OceanDrive.exe" echo fake ocean drive
call :run "%ROOT%\zip-vd" "%HOME%\launchers\OceanDrive\OceanDrive.exe" /y
call :rc 0 "P14 OceanDrive.exe given: succeeds"
call :exists "%LOCAL%\victory\mods\Kerosene.asi" "P14 installed into VIctory's mods folder"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%HOME%\Pictures"
call :run "%ROOT%\zip-vd" "%HOME%\Pictures" /y
call :rc 1 "P6 a folder that's no emulator's: stops"
call :missing "%HOME%\Pictures\mods" "P6 nothing made there"

call :reset
call :zip_vd "%ROOT%\zip-vd"
mkdir "%HOME%\Games\GTA6"
> "%HOME%\Games\GTA6\darner.exe" echo fake darner
call :run "%ROOT%\zip-vd" "%HOME%\Games\GTA6\darner.exe" /y
call :rc 0 "P7 darner.exe itself given (dragged in): succeeds"
call :exists "%LOCAL%\darner\mods\Kerosene.asi" "P7 installed into darner's home"

call :reset
call :zip_vd "%ROOT%\zip-vd"
call :run "%ROOT%\zip-vd" "%HOME%\no such folder" /y
call :rc 1 "P8 a folder that doesn't exist: stops"

rem ============================ bandaid (a larp fork run from source) ============================
rem bandaid (dasidk/bandaid) runs target\release\bandaid.exe from its source folder (.larp-root); like Vodka it
rem has no bin folder, so the loader goes beside the program and mods\ next to it.

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_bandaid "%HOME%\src\bandaid"
call :run "%ROOT%\zip-larp" "%HOME%\src\bandaid" /y
call :rc 0 "B1 bandaid's source folder named: succeeds"
call :same "%ROOT%\zip-larp\bin\xinput1_4.dll" "%HOME%\src\bandaid\target\release\xinput1_4.dll" "B1 loader beside bandaid.exe"
call :same "%ROOT%\zip-larp\mods\Kerosene.asi" "%HOME%\src\bandaid\target\release\mods\Kerosene.asi" "B1 Kerosene.asi in target\release\mods"
call :exists "%HOME%\src\bandaid\target\release\mods\ViceHook.dll" "B1 ViceHook.dll in target\release\mods"
call :exists "%HOME%\src\bandaid\target\release\mods\Kerosene\banner.png" "B1 data folder in target\release\mods"
call :exists "%HOME%\src\bandaid\target\release\SDL3.dll" "B1 SDL3.dll beside bandaid.exe (there was none)"
call :missing "%HOME%\src\bandaid\mods" "B1 nothing in the source folder itself"
call :missing "%HOME%\src\bandaid\target\release\bin" "B1 no bin folder made"
call :exists "%HOME%\src\bandaid\target\release\bandaid.exe" "B1 bandaid.exe untouched"
call :has "%LOCAL%\Kerosene\installer-larp-folder.txt" "bandaid" "B1 folder remembered"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_bandaid "%HOME%\src\bandaid"
call :run "%ROOT%\zip-larp" "%HOME%\src\bandaid\target\release" /y
call :rc 0 "B2 target\release named: succeeds"
call :exists "%HOME%\src\bandaid\target\release\mods\Kerosene.asi" "B2 installed in target\release\mods"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_bandaid "%HOME%\src\bandaid"
call :run "%ROOT%\zip-larp" "%HOME%\src\bandaid\target\release\bandaid.exe" /y
call :rc 0 "B3 bandaid.exe itself named (dragged): succeeds"
call :exists "%HOME%\src\bandaid\target\release\xinput1_4.dll" "B3 loader beside bandaid.exe"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_bandaid "%HOME%\Desktop\launchers\bandaid"
set "KEROSENE_LARP_SEARCH=%HOME%\Desktop"
call :run "%ROOT%\zip-larp" /y
call :rc 0 "B4 bandaid found by searching: succeeds"
call :exists "%HOME%\Desktop\launchers\bandaid\target\release\mods\Kerosene.asi" "B4 installed where it was found"

call :reset
call :zip_larp "%ROOT%\zip-larp"
mkdir "%HOME%\src\larp\target\release"
> "%HOME%\src\larp\.larp-root" echo larp source
> "%HOME%\src\larp\target\release\larp.exe" echo fake larp built from source
call :run "%ROOT%\zip-larp" "%HOME%\src\larp" /y
call :rc 0 "B5 larp built from source named: succeeds"
call :exists "%HOME%\src\larp\target\release\xinput1_4.dll" "B5 loader beside larp.exe"
call :exists "%HOME%\src\larp\target\release\mods\Kerosene.asi" "B5 installed in target\release\mods"

call :reset
call :zip_vd "%ROOT%\zip-vd"
call :fake_bandaid "%HOME%\src\bandaid"
call :run "%ROOT%\zip-vd" "%HOME%\src\bandaid" /y
call :rc 1 "B6 bandaid's folder given to the VIctory / darner zip: stops (the larp zip is for it)"
call :missing "%HOME%\src\bandaid\target\release\mods" "B6 nothing installed there"

call :reset
call :zip_larp "%ROOT%\zip-larp"
call :fake_bandaid "%HOME%\src\bandaid"
> "%HOME%\src\bandaid\target\release\xinput1_4.dll" echo another mod's xinput
call :run "%ROOT%\zip-larp" "%HOME%\src\bandaid" /y
call :rc 0 "B7 another mod's xinput1_4.dll beside bandaid.exe, /y: succeeds"
call :same "%ROOT%\zip-larp\bin\xinput1_4.dll" "%HOME%\src\bandaid\target\release\xinput1_4.dll" "B7 loader in place"
call :backup_has "%HOME%\src\bandaid\target\release" "xinput1_4.dll" "B7 the other xinput1_4.dll saved"

rem ============================= install.bat for update.bat ==============================
rem The installer notes each folder it installs into (installs.txt), writes Kerosene\version.txt, and its /list
rem and /which modes tell update.bat where Kerosene is and which version each copy has.

call :reset
call :pkg "%ROOT%\zip-vd" 0.0.1-alpha vd
mkdir "%LOCAL%\victory"
call :run "%ROOT%\zip-vd" /y
call :rc 0 "I1 fresh VIctory: succeeds"
call :has "%LOCAL%\victory\mods\Kerosene\version.txt" "0.0.1-alpha" "I1 version.txt written"
call :lines "%LOCAL%\Kerosene\installs.txt" "victory.mods" 1 "I1 folder noted in installs.txt"
call :exists "%LOCAL%\victory\mods\Kerosene\update.bat" "I1 update.bat in the Kerosene folder"
call :exists "%LOCAL%\victory\mods\Kerosene\updater\install.bat" "I1 the installer update.bat uses is there"
call :run "%ROOT%\zip-vd" victory /y
call :lines "%LOCAL%\Kerosene\installs.txt" "victory.mods" 1 "I1 run again: still one line for it"

call :reset
call :pkg "%ROOT%\zip-vd" 0.0.1-alpha vd
call :pkg "%ROOT%\zip-larp" 0.0.2-alpha larp
mkdir "%LOCAL%\victory" "%LOCAL%\darner"
call :fake_larp "%HOME%\Desktop\larp"
call :fake_larp "%HOME%\Desktop\larp-clean"
call :run "%ROOT%\zip-vd" victory /y
call :run "%ROOT%\zip-larp" "%HOME%\Desktop\larp" /y
set "KEROSENE_LARP_SEARCH=%HOME%\Desktop"
call :run_to "%ROOT%\list.txt" "%ROOT%\zip-vd" /list
call :rc 0 "I2 /list: succeeds"
call :lines "%ROOT%\list.txt" "KEROSENE-INSTALL" 2 "I2 /list: two copies (VIctory and larp)"
call :has "%ROOT%\list.txt" "|victory|" "I2 /list: VIctory, to pass as victory"
call :lines "%ROOT%\list.txt" "victory.mods.0.0.1-alpha" 1 "I2 /list: VIctory's version"
call :lines "%ROOT%\list.txt" "larp.mods.0.0.2-alpha" 1 "I2 /list: larp's version"
call :lines "%ROOT%\list.txt" "darner" 0 "I2 /list: darner without Kerosene isn't listed"
call :lines "%ROOT%\list.txt" "larp-clean" 0 "I2 /list: a larp without Kerosene isn't listed"
call :exists "%LOCAL%\victory\mods\Kerosene.asi" "I2 /list changed nothing"

call :reset
call :pkg "%ROOT%\zip-larp" 0.0.2-alpha larp
call :fake_larp "%HOME%\Games\larp"
call :run "%ROOT%\zip-larp" "%HOME%\Games\larp" /y
call :run_to "%ROOT%\which.txt" "%ROOT%\zip-larp" /which "%HOME%\Games\larp\mods"
call :has "%ROOT%\which.txt" "|larp|larp|" "I3 /which on larp's mods folder: larp, larp zip"
call :lines "%ROOT%\which.txt" "larp.mods.0.0.2-alpha" 1 "I3 /which: its version"
call :fake_larp "%HOME%\Games\larp2"
call :run_to "%ROOT%\which.txt" "%ROOT%\zip-larp" /which "%HOME%\Games\larp2"
call :lines "%ROOT%\which.txt" "larp2.mods.-$" 1 "I3 /which on a larp without Kerosene: version -"
call :missing "%HOME%\Games\larp2\mods" "I3 /which changed nothing"
call :run_to "%ROOT%\which.txt" "%ROOT%\zip-larp" /which "%HOME%\Documents"
call :rc 1 "I3 /which on a folder that isn't a layer's: exit 1"

call :reset
call :pkg "%ROOT%\zip-vd" 0.0.1-alpha vd
mkdir "%LOCAL%\victory"
call :run "%ROOT%\zip-vd" victory /y
call :run "%LOCAL%\victory\mods\Kerosene\updater" victory /y
call :rc 1 "I4 the updater's own copy of install.bat, run by hand: stops"

rem ===================================== update.bat =====================================
rem A fake release feed (T_FEED: github.json / forgejo.json and the files, as the API lists them) stands in for
rem GitHub and the git.kerosene.gg mirror; nothing goes to the internet. The zips are made with tar, as release.bat makes them.

call :reset
call :pkg "%ROOT%\old" 0.0.1-alpha vd
mkdir "%LOCAL%\victory"
call :run "%ROOT%\old" victory /y
> "%LOCAL%\victory\mods\Kerosene\settings.ini" echo user=1
call :feed_make "%ROOT%\feed" 0.0.2-alpha
call :urun "%ROOT%\old" /y
call :rc 0 "U1 an older VIctory copy: succeeds"
call :same "%ROOT%\feed\pkg-0.0.2-alpha-vd\mods\Kerosene.asi" "%LOCAL%\victory\mods\Kerosene.asi" "U1 the new Kerosene.asi is in"
call :has "%LOCAL%\victory\mods\Kerosene\settings.ini" "user=1" "U1 settings kept"
call :has "%LOCAL%\victory\mods\Kerosene\version.txt" "0.0.2-alpha" "U1 version.txt says the new version"
call :backup_has "%LOCAL%\victory" "Kerosene.asi" "U1 the old Kerosene.asi saved"
call :has "%ROOT%\update-out.txt" "Updated" "U1 says what it updated"
call :missing "%LOCAL%\Kerosene\update" "U1 downloads deleted afterwards"

call :reset
call :pkg "%ROOT%\cur" 0.0.2-alpha vd
mkdir "%LOCAL%\victory"
call :run "%ROOT%\cur" victory /y
call :feed_make "%ROOT%\feed" 0.0.2-alpha
call :urun "%ROOT%\cur" /y
call :rc 0 "U2 already up to date: succeeds"
call :has "%ROOT%\update-out.txt" "Everything is up to date" "U2 says so"
call :missing "%LOCAL%\victory\Kerosene-backup" "U2 nothing replaced"
call :has "%ROOT%\update-out.txt" "nothing was downloaded" "U2 nothing downloaded"

call :reset
call :pkg "%ROOT%\oldvd" 0.0.1-alpha vd
call :pkg "%ROOT%\oldlarp" 0.0.1-alpha larp
mkdir "%LOCAL%\victory" "%LOCAL%\darner"
call :fake_larp "%HOME%\Desktop\larp"
call :run "%ROOT%\oldvd" both /y
call :run "%ROOT%\oldlarp" "%HOME%\Desktop\larp" /y
call :feed_make "%ROOT%\feed" 0.0.2-alpha
set "KEROSENE_LARP_SEARCH=%HOME%\Desktop"
call :urun "%ROOT%\oldvd" /y
call :rc 0 "U3 VIctory, darner and larp: succeeds"
call :same "%ROOT%\feed\pkg-0.0.2-alpha-vd\mods\Kerosene.asi" "%LOCAL%\victory\mods\Kerosene.asi" "U3 VIctory updated"
call :same "%ROOT%\feed\pkg-0.0.2-alpha-vd\mods\Kerosene.asi" "%LOCAL%\darner\mods\Kerosene.asi" "U3 darner updated"
call :same "%ROOT%\feed\pkg-0.0.2-alpha-larp\mods\Kerosene.asi" "%HOME%\Desktop\larp\mods\Kerosene.asi" "U3 larp updated"
call :same "%ROOT%\feed\pkg-0.0.2-alpha-larp\bin\xinput1_4.dll" "%HOME%\Desktop\larp\bin\xinput1_4.dll" "U3 larp's loader from the larp zip"
call :has "%LOCAL%\darner\darner-settings.txt" "DARNER_MODS=1" "U3 darner's mods folder still on"

call :reset
call :pkg "%ROOT%\old" 0.0.1-alpha vd
mkdir "%LOCAL%\victory"
call :run "%ROOT%\old" victory /y
call :feed_make "%ROOT%\feed" 0.0.2-alpha bad
call :urun "%ROOT%\old" /y
call :rc 1 "U4 a download whose SHA-256 doesn't match: stops"
call :same "%ROOT%\old\mods\Kerosene.asi" "%LOCAL%\victory\mods\Kerosene.asi" "U4 nothing installed"
call :has "%ROOT%\update-out.txt" "SHA-256" "U4 says why"

call :reset
call :pkg "%ROOT%\old" 0.0.1-alpha vd
mkdir "%LOCAL%\victory" "%ROOT%\feed"
call :run "%ROOT%\old" victory /y
call :urun "%ROOT%\old" /y
call :rc 1 "U5 no server answers: stops"
call :same "%ROOT%\old\mods\Kerosene.asi" "%LOCAL%\victory\mods\Kerosene.asi" "U5 nothing changed"
call :has "%ROOT%\update-out.txt" "Couldn't get the newest release" "U5 says so"

call :reset
call :pkg "%ROOT%\old" 0.0.1-alpha vd
mkdir "%LOCAL%\victory"
call :run "%ROOT%\old" victory /y
call :feed_make "%ROOT%\feed" 0.0.2-alpha
copy /y "%SystemRoot%\System32\ping.exe" "%ROOT%\kerosene-test-game.exe" >nul
start "" /b "%ROOT%\kerosene-test-game.exe" -n 30 127.0.0.1 >nul
call :urun "%ROOT%\old" /y
taskkill /f /im kerosene-test-game.exe >nul 2>&1
call :rc 1 "U6 the game running: stops"
call :same "%ROOT%\old\mods\Kerosene.asi" "%LOCAL%\victory\mods\Kerosene.asi" "U6 nothing changed"
call :has "%ROOT%\update-out.txt" "Close the game first" "U6 says so"

call :reset
call :pkg "%ROOT%\new" 0.0.3-alpha vd
mkdir "%LOCAL%\victory"
call :run "%ROOT%\new" victory /y
call :feed_make "%ROOT%\feed" 0.0.2-alpha
call :urun "%ROOT%\new" /y
call :rc 0 "U7 a copy newer than the release: succeeds"
call :same "%ROOT%\new\mods\Kerosene.asi" "%LOCAL%\victory\mods\Kerosene.asi" "U7 left alone (no downgrade)"
call :has "%ROOT%\update-out.txt" "newer than the newest release" "U7 says so"

call :reset
call :pkg "%ROOT%\old" 0.0.1-alpha vd
mkdir "%LOCAL%\victory"
call :run "%ROOT%\old" victory /y
call :feed_make "%ROOT%\feed" 0.0.2-alpha
call :urun "%LOCAL%\victory\mods\Kerosene" /y
call :rc 0 "U8 run from the Kerosene folder's update.bat (which the update replaces): succeeds"
call :same "%ROOT%\feed\pkg-0.0.2-alpha-vd\mods\Kerosene.asi" "%LOCAL%\victory\mods\Kerosene.asi" "U8 updated"
call :same "%ROOT%\feed\pkg-0.0.2-alpha-vd\update.bat" "%LOCAL%\victory\mods\Kerosene\update.bat" "U8 update.bat itself updated"

call :reset
call :pkg "%ROOT%\oldlarp" 0.0.1-alpha larp
call :fake_larp "%HOME%\far\away\larp"
call :run "%ROOT%\oldlarp" "%HOME%\far\away\larp" /y
del /q "%LOCAL%\Kerosene\installs.txt" "%LOCAL%\Kerosene\installer-larp-folder.txt" 2>nul
call :feed_make "%ROOT%\feed" 0.0.2-alpha
call :urun "%ROOT%\oldlarp" /check
call :has "%ROOT%\update-out.txt" "Couldn't find Kerosene" "U9 a larp nothing knows about isn't found"
call :urun "%ROOT%\oldlarp" "%HOME%\far\away\larp" /y
call :rc 0 "U9 that larp folder named: succeeds"
call :same "%ROOT%\feed\pkg-0.0.2-alpha-larp\mods\Kerosene.asi" "%HOME%\far\away\larp\mods\Kerosene.asi" "U9 updated"

call :reset
call :pkg "%ROOT%\old" 0.0.1-alpha vd
mkdir "%HOME%\custom\mods"
call :run "%ROOT%\old" "%HOME%\custom\mods" /y
call :feed_make "%ROOT%\feed" 0.0.2-alpha
call :urun "%ROOT%\old" /y
call :rc 0 "U10 a mods folder the installer noted: succeeds"
call :same "%ROOT%\feed\pkg-0.0.2-alpha-vd\mods\Kerosene.asi" "%HOME%\custom\mods\Kerosene.asi" "U10 updated"

call :reset
call :pkg "%ROOT%\old" 0.0.1-alpha vd
mkdir "%LOCAL%\victory"
call :run "%ROOT%\old" victory /y
call :feed_make "%ROOT%\feed" 0.0.2-alpha
call :urun "%ROOT%\old" /check
call :rc 0 "U11 /check: succeeds"
call :has "%ROOT%\update-out.txt" "0.0.1-alpha: update to 0.0.2-alpha" "U11 shows what would be updated"
call :same "%ROOT%\old\mods\Kerosene.asi" "%LOCAL%\victory\mods\Kerosene.asi" "U11 changes nothing"

call :reset
call :pkg "%ROOT%\old" 0.0.1-alpha vd
mkdir "%LOCAL%\victory"
call :run "%ROOT%\old" victory /y
call :feed_make "%ROOT%\feed" 0.0.2-alpha
call :feed_make "%ROOT%\feed" 0.0.3-alpha nosums
call :urun "%ROOT%\old" /y
call :rc 0 "U12 the newest release has no SHA-256 list: the newest that has one is used"
call :same "%ROOT%\feed\pkg-0.0.2-alpha-vd\mods\Kerosene.asi" "%LOCAL%\victory\mods\Kerosene.asi" "U12 updated to 0.0.2"

call :reset
call :pkg "%ROOT%\old" 0.0.1-alpha vd
mkdir "%LOCAL%\victory" "%ROOT%\feed"
call :run "%ROOT%\old" victory /y
> "%ROOT%\feed\github.json" echo not json
call :feed_make "%ROOT%\feed" 0.0.2-alpha mirror
call :urun "%ROOT%\old" /y
call :rc 0 "U13 GitHub answers nonsense: the git.kerosene.gg mirror is used"
call :same "%ROOT%\feed\pkg-0.0.2-alpha-vd\mods\Kerosene.asi" "%LOCAL%\victory\mods\Kerosene.asi" "U13 updated"

call :reset
call :pkg "%ROOT%\old" 0.0.1-alpha vd
call :run "%ROOT%\old" minixs /y
call :feed_make "%ROOT%\feed" 0.0.2-alpha
call :urun "%ROOT%\old" /y
call :rc 0 "U14 MiniXS: succeeds"
call :same "%ROOT%\feed\pkg-0.0.2-alpha-larp\mods\Kerosene.asi" "%LOCAL%\larp\mods\Kerosene.asi" "U14 updated"

call :reset
call :pkg "%ROOT%\old" 0.0.1-alpha vd
mkdir "%LOCAL%\victory"
call :run "%ROOT%\old" victory /y
rem A Kerosene.asi from before the version marker: only "v<version>" between two zero bytes, as in 0.10.1.
set "KS_T=%LOCAL%\victory\mods\Kerosene.asi"
powershell -NoProfile -NonInteractive -Command "[IO.File]::WriteAllBytes($env:KS_T, [Text.Encoding]::ASCII.GetBytes('[Kerosene] OLD Despawn Previous' + [char]0 + 'v0.0.1-alpha' + [char]0))" >nul 2>&1
call :feed_make "%ROOT%\feed" 0.0.2-alpha
call :urun "%ROOT%\old" /check
call :has "%ROOT%\update-out.txt" "0.0.1-alpha: update to 0.0.2-alpha" "U15 an older build's version is read too"

rem The updater does nothing antivirus heuristics take for a downloader script: it downloads with Windows' own
rem curl.exe (PowerShell only reads local files), never bypasses PowerShell's execution policy, and doesn't run
rem a copy of itself from the temp folder.
call :lines "%UPDATER%" "ExecutionPolicy" 0 "U16 no -ExecutionPolicy Bypass"
call :lines "%UPDATER%" "Invoke-WebRequest" 0 "U16 PowerShell downloads nothing (Invoke-WebRequest)"
call :lines "%UPDATER%" "Invoke-RestMethod" 0 "U16 PowerShell downloads nothing (Invoke-RestMethod)"
call :lines "%UPDATER%" "DownloadFile" 0 "U16 PowerShell downloads nothing (DownloadFile)"
call :lines "%UPDATER%" "WebClient" 0 "U16 PowerShell downloads nothing (WebClient)"
call :lines "%UPDATER%" "SecurityProtocol" 0 "U16 PowerShell downloads nothing (SecurityProtocol)"
rem Kerosene-update followed by anything but r: the old temp folder, not the curl user agent Kerosene-updater.
call :lines "%UPDATER%" "Kerosene-update[^r]" 0 "U16 no copy of itself in the temp folder"
call :has "%UPDATER%" "System32\curl.exe" "U16 downloads use Windows' curl.exe"

rem ====================================== done =======================================
set "KEROSENE_LARP_SEARCH="
echo.
echo %PASS% passed, %FAIL% failed.
>> "%RESULTS%" echo %PASS% passed, %FAIL% failed.
if %FAIL%==0 (rd /s /q "%ROOT%" 2>nul) else (echo The test folders are left in "%ROOT%". The installer's output is in "%LOG%".)
if "%~1"=="" pause
if %FAIL%==0 exit /b 0
exit /b 1


rem ===================================== helpers =====================================
:reset
set "KEROSENE_LARP_SEARCH=%ROOT%\nowhere"
if exist "%ROOT%" rd /s /q "%ROOT%"
mkdir "%ROOT%\local" "%ROOT%\home\Desktop" "%ROOT%\home\Downloads" "%ROOT%\home\Documents" "%ROOT%\tmp"
set "LOCAL=%ROOT%\local"
set "HOME=%ROOT%\home"
set "T_DARNER_HOME="
set "T_FEED=%ROOT%\feed"
exit /b 0

:zip_vd
rem Laid out as release.bat lays out the zip: update.bat beside install.bat, and in the Kerosene folder with the
rem copy of install.bat it uses to find Kerosene (Kerosene\updater\install.bat).
mkdir "%~1\mods\Kerosene\themes" "%~1\mods\Kerosene\updater" "%~1\licenses" 2>nul
copy /y "%INSTALLER%" "%~1\install.bat" >nul
copy /y "%UPDATER%" "%~1\update.bat" >nul
copy /y "%UPDATER%" "%~1\mods\Kerosene\update.bat" >nul
copy /y "%INSTALLER%" "%~1\mods\Kerosene\updater\install.bat" >nul
> "%~1\mods\Kerosene.asi" echo [Kerosene] NEW Despawn Previous Kerosene-SingleInstance/1
> "%~1\mods\ViceHook.dll" echo no .asi plugins in the ViceHook folder NEW
> "%~1\mods\Kerosene\banner.png" echo new banner
> "%~1\mods\Kerosene\vehicles.txt" echo new vehicles
> "%~1\mods\Kerosene\themes\README.txt" echo themes
> "%~1\INSTALL.txt" echo install guide
exit /b 0

:zip_larp
call :zip_vd "%~1"
mkdir "%~1\bin" "%~1\sdl3" 2>nul
> "%~1\bin\xinput1_4.dll" echo ViceHook loader NEW
> "%~1\sdl3\SDL3.dll" echo SDL3 from the zip
exit /b 0

:fake_vodka
mkdir "%~1\licenses" "%~1\scripts" 2>nul
> "%~1\vodka.exe" echo fake vodka
> "%~1\vodka-launcher.exe" echo fake vodka launcher
> "%~1\CHANGELOG.md" echo vodka changelog
> "%~1\licenses\vodka-license.txt" echo vodka licence
exit /b 0

:fake_larp
mkdir "%~1\bin" 2>nul
> "%~1\bin\larp.exe" echo fake larp
> "%~1\series-x.cmd" echo fake
exit /b 0

:fake_nerr
mkdir "%~1\runtime\bin" "%~1\runtime\data\7952987A" "%~1\runtime\mods\Menyoo" 2>nul
> "%~1\Nerr Launcher.exe" echo fake Nerr launcher
> "%~1\runtime\bin\larp.exe" echo fake larp
> "%~1\runtime\options.ini" echo menyoo = off
> "%~1\runtime\mods\Menyoo\dxgi.dll" echo fake Menyoo proxy
exit /b 0

:fake_bandaid
mkdir "%~1\target\release" "%~1\scripts" 2>nul
> "%~1\.larp-root" echo larp source root
> "%~1\series-x.cmd" echo fake
> "%~1\configure.cmd" echo fake
> "%~1\target\release\bandaid.exe" echo fake bandaid
> "%~1\target\release\bandaid-launcher.exe" echo fake bandaid launcher
exit /b 0

:old_kerosene
> "%~1" echo [Kerosene] OLD Despawn Previous
exit /b 0

:pkg
rem %1 folder, %2 version, %3 vd or larp: a release zip's files for that version, its version written in as release.bat
rem does (also over one already written in, when the installer under test is a release zip's), and a Kerosene.asi
rem that carries the version the way the real one does (KEROSENE-VERSION:<version>:).
if /i "%~3"=="larp" call :zip_larp "%~1"
if /i not "%~3"=="larp" call :zip_vd "%~1"
> "%~1\mods\Kerosene.asi" echo [Kerosene] NEW %~2 Despawn Previous KEROSENE-VERSION:%~2:
set "KS_PD=%~1"
set "KS_PV=%~2"
powershell -NoProfile -NonInteractive -Command "foreach ($f in @('install.bat','update.bat','mods\Kerosene\update.bat','mods\Kerosene\updater\install.bat')) { $p=Join-Path $env:KS_PD $f; if (Test-Path -LiteralPath $p) { $t=[IO.File]::ReadAllText($p).Replace('{VERSION}', $env:KS_PV); $t=[regex]::Replace($t, '(?m)^set \x22VER=[^\r\n]*', ('set '+[char]34+'VER='+$env:KS_PV+[char]34)); [IO.File]::WriteAllText($p, $t) } }" >nul 2>&1
exit /b 0

:feed_make
rem %1 the feed folder, %2 version, %3 bad (a wrong SHA-256 in its list), nosums (no SHA-256 list attached) or mirror
rem (listed in forgejo.json, the git.kerosene.gg mirror, instead of github.json). Each call adds a release in front of the others.
call :pkg "%~1\pkg-%~2-vd" "%~2" vd
call :pkg "%~1\pkg-%~2-larp" "%~2" larp
tar -a -c -f "%~1\Kerosene-%~2-victory-darner.zip" -C "%~1\pkg-%~2-vd" install.bat update.bat INSTALL.txt mods licenses >nul 2>&1
tar -a -c -f "%~1\Kerosene-%~2-larp.zip" -C "%~1\pkg-%~2-larp" install.bat update.bat INSTALL.txt bin sdl3 mods licenses >nul 2>&1
set "KS_FD=%~1"
set "KS_FV=%~2"
set "KS_OPT=%~3"
powershell -NoProfile -NonInteractive -Command "$d=$env:KS_FD; $v=$env:KS_FV; $o=$env:KS_OPT; $names=@(('Kerosene-'+$v+'-victory-darner.zip'),('Kerosene-'+$v+'-larp.zip')); $sn='Kerosene-'+$v+'-SHA256SUMS.txt'; $lines=@(); foreach ($n in $names) { $h=(Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $d $n)).Hash.ToLower(); if ($o -eq 'bad') { $h='0'*64 }; $lines+=($h+'  '+$n) }; [IO.File]::WriteAllLines((Join-Path $d $sn),[string[]]$lines); $all=$names; if ($o -ne 'nosums') { $all+=$sn }; $as=@(); foreach ($n in $all) { $p=Join-Path $d $n; $as+=[pscustomobject]@{name=$n;size=(Get-Item -LiteralPath $p).Length;browser_download_url=$p} }; $rel=[pscustomobject]@{tag_name=('v'+$v);draft=$false;prerelease=$true;assets=$as}; $j=Join-Path $d 'github.json'; if ($o -eq 'mirror') { $j=Join-Path $d 'forgejo.json' }; $old=@(); if (Test-Path -LiteralPath $j) { $x=Get-Content -Raw -LiteralPath $j | ConvertFrom-Json; $old=@($x) }; $list=@($rel)+$old; [IO.File]::WriteAllText($j,(ConvertTo-Json -InputObject $list -Depth 5))" >nul 2>&1
exit /b 0

:run_to
rem %1 the file for the installer's output, %2 the folder with install.bat, then its arguments
set "OUTF=%~1"
set "RUNDIR=%~2"
shift
shift
>> "%LOG%" echo ==== "%RUNDIR%" %1 %2 %3
setlocal
set "LOCALAPPDATA=%LOCAL%"
set "USERPROFILE=%HOME%"
set "OneDrive="
set "DARNER_HOME=%T_DARNER_HOME%"
cmd /d /c call "%RUNDIR%\install.bat" %1 %2 %3 /nopause > "%OUTF%" 2>&1
set "GOT=%ERRORLEVEL%"
type "%OUTF%" >> "%LOG%"
endlocal & set "GOT=%GOT%"
exit /b 0

:urun
rem %1 the folder with update.bat, then its arguments. The feed stands in for the servers; the "game" is
rem kerosene-test-game.exe; downloads go under %ROOT%\tmp. Its output is in %ROOT%\update-out.txt.
set "RUNDIR=%~1"
shift
>> "%LOG%" echo ==== update.bat "%RUNDIR%" %1 %2 %3
setlocal
set "LOCALAPPDATA=%LOCAL%"
set "USERPROFILE=%HOME%"
set "OneDrive="
set "TEMP=%ROOT%\tmp"
set "TMP=%ROOT%\tmp"
set "DARNER_HOME=%T_DARNER_HOME%"
set "KEROSENE_UPDATE_FEED=%T_FEED%"
set "KEROSENE_UPDATE_PROCS=kerosene-test-game.exe"
cmd /d /c call "%RUNDIR%\update.bat" %1 %2 %3 /nopause > "%ROOT%\update-out.txt" 2>&1
set "GOT=%ERRORLEVEL%"
type "%ROOT%\update-out.txt" >> "%LOG%"
endlocal & set "GOT=%GOT%"
exit /b 0

:run
set "RUNDIR=%~1"
shift
>> "%LOG%" echo ==== "%RUNDIR%" %1 %2 %3
setlocal
set "LOCALAPPDATA=%LOCAL%"
set "USERPROFILE=%HOME%"
set "OneDrive="
rem Never the tester's own darner home: only the one a test asks for.
set "DARNER_HOME=%T_DARNER_HOME%"
rem In its own cmd, so a mistake in install.bat fails that test instead of stopping the whole run.
cmd /d /c call "%RUNDIR%\install.bat" %1 %2 %3 /nopause >> "%LOG%" 2>&1
set "GOT=%ERRORLEVEL%"
endlocal & set "GOT=%GOT%"
exit /b 0

:rc
if "%GOT%"=="%~1" (call :pass "%~2") else (call :fail "%~2 [exit code %GOT%, wanted %~1]")
exit /b 0

:same
fc /b "%~1" "%~2" >nul 2>&1 && (call :pass "%~3") || (call :fail "%~3")
exit /b 0

:exists
if exist "%~1" (call :pass "%~2") else (call :fail "%~2")
exit /b 0

:missing
if not exist "%~1" (call :pass "%~2") else (call :fail "%~2")
exit /b 0

:has
findstr /l /c:"%~2" "%~1" >nul 2>&1 && (call :pass "%~3") || (call :fail "%~3")
exit /b 0

:lines
rem %1 file, %2 findstr regex, %3 how many lines must match, %4 the test's name
set /a N=0
for /f %%C in ('findstr /r /i /c:"%~2" "%~1" 2^>nul ^| find /c /v ""') do set /a N=%%C
if "%N%"=="%~3" (call :pass "%~4") else (call :fail "%~4 [%N%]")
exit /b 0

:backup_has
set "FOUND="
for /d %%B in ("%~1\Kerosene-backup\*") do if exist "%%~B\%~2" set "FOUND=1"
if defined FOUND (call :pass "%~3") else (call :fail "%~3")
exit /b 0

:count_dirs
set /a N=0
for /d %%B in ("%~1") do set /a N+=1
if %N% LEQ %~2 (call :pass "%~3") else (call :fail "%~3 [%N%]")
exit /b 0

:only_one_kerosene
set /a N=0
for %%F in ("%~1\*.asi") do findstr /m /l /c:"[Kerosene] " "%%~F" >nul 2>&1 && set /a N+=1
if %N%==1 (call :pass "%~2") else (call :fail "%~2 [%N%]")
exit /b 0

:pass
set /a PASS+=1
echo   ok    %~1
>> "%RESULTS%" echo   ok    %~1
exit /b 0

:fail
set /a FAIL+=1
echo   FAIL  %~1
>> "%RESULTS%" echo   FAIL  %~1
exit /b 0
