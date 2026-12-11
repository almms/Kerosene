@echo off
rem =================================================================================================
rem  Kerosene {VERSION} - installer
rem
rem  Extract the zip, then double-click this file. It finds your emulator's folder, copies Kerosene in,
rem  and leaves exactly one copy of Kerosene and one of ViceHook there, so nothing runs twice.
rem
rem  What it does, and nothing else:
rem   - works only in this folder and your emulator's folder: no admin rights, no internet, no registry;
rem   - copies Kerosene.asi, ViceHook.dll and the Kerosene folder (from the larp zip also
rem     bin\xinput1_4.dll, the small loader that starts ViceHook under larp; under Vodka it goes
rem     beside vodka.exe instead, which has no bin folder; MiniXS needs no loader: it loads
rem     %LOCALAPPDATA%\larp\mods itself);
rem   - moves second copies of Kerosene or ViceHook out of the mods folder (an older Kerosene.asi kept
rem     under another name, ViceVI.asi, "ViceHook - Copy.dll", ...);
rem   - saves everything it replaces or moves in a Kerosene-backup folder next to the mods folder
rem     (the last 3 installs are kept), so you can put anything back;
rem   - larp zip: puts sdl3\SDL3.dll (SDL 3, so larp reads PlayStation and Switch pads) into larp's bin
rem     folder (beside vodka.exe for Vodka) only when there is no SDL3.dll there; a layer's own is never replaced;
rem   - keeps your settings, bookmarks and saved outfits (they aren't in the zip);
rem   - remembers your larp folder in %LOCALAPPDATA%\Kerosene\installer-larp-folder.txt (Vodka's in
rem     installer-vodka-folder.txt) for next time.
rem   - writes the version into the Kerosene folder (Kerosene\version.txt) and notes each folder it installs
rem     into in %LOCALAPPDATA%\Kerosene\installs.txt, so update.bat finds every copy later.
rem  Rather do it by hand? INSTALL.txt has the steps. To update later, run update.bat (in this zip, and in the
rem  Kerosene folder of every install): it downloads the newest release and runs its install.bat for each copy.
rem
rem  Double-clicked, it asks first: [1] find the game by itself (recommended), or [2] paste the folder you start the
rem  game from (it then works out where that emulator loads mods from).
rem
rem  Options (double-clicking needs none; any of them skips that first question):
rem    install.bat victory, darner or both     which emulator (foxhound and Ocean Drive use VIctory's folder)
rem    install.bat "D:\Games\larp"              which larp folder (larp zip)
rem    install.bat "D:\Games\Nerr-Windows-x64"  Nerr's folder works too: Kerosene goes into its runtime folder
rem    install.bat "D:\Games\vodka"             Vodka's folder works too (the one with vodka.exe; larp zip)
rem    install.bat "D:\src\bandaid"             bandaid (a larp fork built from source): its folder, or
rem                                             target\release with bandaid.exe (larp zip)
rem    install.bat minixs                       MiniXS (a fork of larp): %LOCALAPPDATA%\larp\mods (either zip)
rem    install.bat "C:\Games\GTA6"              VIctory / darner zip: the folder you start the game from (with
rem                                             darner.exe, victory.exe, foxhound.exe or OceanDrive.exe), darner's
rem                                             source / script folder, or a mods folder
rem    /y          don't ask; install into what it finds (stops if that isn't clear)
rem    /nopause    don't wait for a key at the end
rem  For update.bat (they change nothing and print one line per copy:
rem  KEROSENE-INSTALL|<layer>|<zip: vd, larp or any>|<what to pass to install.bat>|<mods folder>|<version>):
rem    /list              every copy of Kerosene on this PC: found the way [1] finds the layers, plus the folders
rem                       in installs.txt; only mods folders with Kerosene.asi in them
rem    /which "<folder>"  the one copy a folder (or victory, darner, minixs) means; version - when Kerosene isn't there yet
rem =================================================================================================
setlocal EnableExtensions DisableDelayedExpansion
set "VER={VERSION}"
if "%VER:~0,1%"=="{" set "VER=dev"
title Kerosene %VER% installer

set "SRC=%~dp0"
set "SRC=%SRC:~0,-1%"
set "YES="
set "NOPAUSE="
set "WANT="
set "RC=0"
set "NOTE_SRC="
set "VODKA="
set "LARP="
set "LISTMODE="
set "REC="
set "FIRST_T="
set /a NDONE=0, NMOVED=0, NC=0

:args
if "%~1"=="" goto args_done
if /i "%~1"=="/y" set "YES=1" & shift & goto args
if /i "%~1"=="-y" set "YES=1" & shift & goto args
if /i "%~1"=="/nopause" set "NOPAUSE=1" & shift & goto args
if /i "%~1"=="-nopause" set "NOPAUSE=1" & shift & goto args
if /i "%~1"=="/list" set "LISTMODE=list" & shift & goto args
if /i "%~1"=="/which" set "LISTMODE=which" & shift & goto args
set "WANT=%~1"
shift
goto args
:args_done
if defined LISTMODE goto list

echo.
echo  Kerosene %VER% installer
echo  =========================
echo.

rem The copy of this file in the Kerosene folder (Kerosene\updater) is update.bat's, to find Kerosene's copies.
for %%I in ("%SRC%") do if /i "%%~nxI"=="updater" if exist "%SRC%\..\update.bat" goto updater_copy

if not exist "%SRC%\mods\Kerosene.asi" goto no_files
if not exist "%SRC%\mods\ViceHook.dll" goto no_files
if not exist "%SRC%\mods\Kerosene\" goto no_files

rem A name for this install's backup folder. Sortable, so only the newest 3 are kept.
set "STAMP="
for /f "delims=" %%T in ('powershell -NoProfile -NonInteractive -Command "Get-Date -Format yyyy-MM-dd_HHmmss" 2^>nul') do set "STAMP=%%T"
if not defined STAMP set "STAMP=install-%RANDOM%%RANDOM%"

rem MiniXS asked for by name (or by its mods folder, or the folder with MiniXS.exe): the same mods\ from either zip.
if defined WANT call :is_minixs "%WANT%" && goto minixs_given

rem Double-clicked (nothing asked for on the command line): first, how to install.
set "MODE=auto"
set "SAID_FOR="
if not defined WANT if not defined YES call :start_menu
if "%MODE%"=="quit" goto cancelled

if exist "%SRC%\bin\xinput1_4.dll" goto larp


rem =================================================================================================
rem  VIctory, foxhound, Ocean Drive and darner: %LOCALAPPDATA%\victory\mods and %LOCALAPPDATA%\darner\mods
rem =================================================================================================
:vd
if not defined SAID_FOR echo  This zip is for VIctory, foxhound, Ocean Drive and darner.
if not defined SAID_FOR echo.
call :homes
set "DSRC="
set "DO_V="
set "DO_D="
set "OWNMODS="
if "%MODE%"=="paste" goto vd_paste
if not defined WANT goto vd_find
if /i "%WANT%"=="victory" set "DO_V=1"
if /i "%WANT%"=="foxhound" set "DO_V=1"
if /i "%WANT%"=="oceandrive" set "DO_V=1"
if /i "%WANT%"=="darner" set "DO_D=1"
if /i "%WANT%"=="both" set "DO_V=1" & set "DO_D=1"
if defined DO_V goto vd_go
if defined DO_D goto vd_go
rem Not a name: a folder (install.bat "<folder>"), the same as pasting it.
call :vd_folder "%WANT%"
if "%VDF%"=="ok" goto vd_go
if "%VDF%"=="minixs" goto minixs_given
echo  Options: victory, darner, both, minixs, or a folder (the one you start the game from).
set "RC=1"
goto end

rem ---- [1] Find it: the emulators' own folders in %LOCALAPPDATA% (darner's home) -----------------------------
:vd_find
echo  Looking for VIctory, foxhound, Ocean Drive and darner...
echo.
set "HAVE_V="
set "HAVE_D="
if exist "%VIC%\" set "HAVE_V=1"
if exist "%DAR%\" set "HAVE_D=1"
if defined HAVE_V if defined HAVE_D goto vd_both
if defined HAVE_V goto vd_only_v
if defined HAVE_D goto vd_only_d
goto vd_none

:vd_both
echo  Found both:
echo    [1] VIctory, foxhound or Ocean Drive:  "%VIC%\mods"
echo    [2] darner:                            "%DAR%\mods"
echo    [3] both
echo    [P] another folder (paste it)
if defined YES set "DO_V=1" & set "DO_D=1" & goto vd_go
choice /c 123PQ /n /m " Install into which? Press 1, 2, 3 or P (Q quits): "
if errorlevel 5 goto cancelled
if errorlevel 4 goto vd_paste
if errorlevel 3 set "DO_V=1" & set "DO_D=1" & goto vd_go
if errorlevel 2 set "DO_D=1" & goto vd_go
set "DO_V=1"
goto vd_go

:vd_only_v
echo  Found VIctory's mods folder (foxhound and Ocean Drive load mods from it too):
echo    "%VIC%\mods"
if defined YES set "DO_V=1" & goto vd_go
choice /c YDPQ /n /m " Install there? Y = yes, D = darner instead, P = paste another folder, Q = quit: "
if errorlevel 4 goto cancelled
if errorlevel 3 goto vd_paste
if errorlevel 2 set "DO_D=1" & goto vd_go
set "DO_V=1"
goto vd_go

:vd_only_d
echo  Found darner's mods folder (darner.exe loads mods from it, wherever darner.exe is):
echo    "%DAR%\mods"
if defined YES set "DO_D=1" & goto vd_go
choice /c YVPQ /n /m " Install there? Y = yes, V = VIctory / foxhound / Ocean Drive instead, P = paste another folder, Q = quit: "
if errorlevel 4 goto cancelled
if errorlevel 3 goto vd_paste
if errorlevel 2 set "DO_V=1" & goto vd_go
set "DO_D=1"
goto vd_go

:vd_none
echo  Couldn't find VIctory's or darner's folder in "%LOCALAPPDATA%" yet (an emulator makes it the
echo  first time it runs).
echo  Playing under larp (CNF), GIMZZY's larp build, larp-amd, Nerr, Vodka or bandaid? Download the larp zip instead.
echo  Playing under MiniXS? Run:  install.bat minixs
if defined YES set "RC=1" & goto end
echo    [1] make VIctory's mods folder now (VIctory, foxhound, Ocean Drive)
echo    [2] make darner's mods folder now
echo    [P] paste the folder you start the game from
choice /c 12PQ /n /m " Press 1, 2 or P (Q quits): "
if errorlevel 4 goto cancelled
if errorlevel 3 goto vd_paste
if errorlevel 2 set "DO_D=1" & goto vd_go
set "DO_V=1"
goto vd_go

rem ---- [2] Paste the folder ------------------------------------------------------------------------------------
:vd_paste
echo.
echo  Drag the file you start the game with onto this window, then press Enter: darner.exe,
echo  OceanDrive.exe, victory.exe or foxhound.exe. Or paste the folder it is in:
echo.
echo    darner                          the folder with darner.exe in it
echo                                    for example: C:\Games\GTA6.Xbox.v1.0.2.1
echo    VIctory, foxhound, Ocean Drive  the folder with victory.exe, foxhound.exe or OceanDrive.exe in it
echo    a mods folder                   if you know which one your emulator loads, for example:
echo                                    %DAR%\mods
echo.
echo  How: open the folder in File Explorer, click the address bar at the top (it shows the folder's
echo  path), press Ctrl+C, then click in this window, press Ctrl+V (or right-click) and press Enter.
echo  Nothing is changed until you press Enter. An empty line quits.
echo.
set "P="
set /p "P= File or folder: "
if not defined P goto cancelled
set "P=%P:"=%"
if not defined P goto cancelled
echo.
call :vd_folder "%P%"
if "%VDF%"=="ok" goto vd_go
if "%VDF%"=="minixs" goto minixs_given
if "%VDF%"=="stop" set "RC=1" & goto end
goto vd_paste

:vd_go
call :wait_closed victory.exe darner.exe
if "%RC%"=="1" goto end
set "REC=VIctory / foxhound / Ocean Drive|vd|victory"
if defined DO_V call :install_mods "%VIC%\mods" "VIctory / foxhound / Ocean Drive" "%VIC%" "F7"
if "%RC%"=="1" goto finish
call :darner_arg
set "REC=darner|vd|%DARG%"
if defined DO_D call :install_mods "%DAR%\mods" "darner" "%DAR%" "F6 (darner keeps F7 for itself)"
if "%RC%"=="1" goto finish
if defined DO_D call :darner_mods "%DAR%" "%DAR%\Kerosene-backup\%STAMP%"
if defined DO_D if defined DSRC call :darner_mods "%DSRC%" "%DAR%\Kerosene-backup\%STAMP%\script-folder"
if "%RC%"=="1" goto finish
set "REC=mods folder|vd|%OWNMODS%"
if defined OWNMODS call :install_mods "%OWNMODS%" "The mods folder you named" "%OWNMODS%\.." "F7 (F6 under darner)"
goto finish

:minixs_given
call :install_minixs
goto finish


rem =================================================================================================
rem  larp (CNF), GIMZZY's larp build, larp-amd: the folder with bin\larp.exe
rem  Nerr: the same layout one folder down, in Nerr-Windows-x64\runtime (bin\larp.exe, mods\ beside it)
rem  Vodka (skuza's fork of larp): the folder with vodka.exe. It has no bin folder: the zip's
rem  bin\xinput1_4.dll goes beside vodka.exe, mods\ next to it (:install_vodka)
rem  LARP is the folder found, whichever of these it is; :kind says which.
rem =================================================================================================
:larp
if not defined SAID_FOR echo  This zip is for larp (CNF), GIMZZY's larp build, larp-amd, Nerr, Vodka, MiniXS and bandaid.
if not defined SAID_FOR echo.
if "%MODE%"=="paste" goto larp_ask
if defined WANT goto larp_given
rem Extracted into larp's or Vodka's folder, or into a folder inside it?
call :is_larp "%SRC%" && goto larp_here
call :is_larp "%SRC%\.." && goto larp_here
call :is_vodka "%SRC%" && goto larp_here_vodka
call :is_vodka "%SRC%\.." && goto larp_here_vodka
echo  Looking for larp, Nerr, Vodka, MiniXS and bandaid...
call :minixs_found
call :larp_running
call :vodka_running
call :larp_remembered
call :vodka_remembered
call :vodka_launcher_config
call :larp_scan
echo.
if %NC%==0 goto larp_none
if %NC%==1 goto larp_found_one
goto larp_choose

:larp_given
call :file_dir WANT
call :is_larp "%WANT%" && goto larp_go
call :is_vodka "%WANT%" && goto larp_given_vodka
call :is_bandaid "%WANT%" && goto larp_given_bandaid
echo  "%WANT%" isn't larp's, Vodka's or bandaid's folder: there's no bin\larp.exe (runtime\bin\larp.exe
echo  for Nerr), vodka.exe or target\release\bandaid.exe in it. For MiniXS, run:  install.bat minixs
set "RC=1"
goto end
:larp_given_vodka
set "LARP=%VODKA%"
goto larp_go
:larp_given_bandaid
set "LARP=%BANDAID%"
goto larp_go

:larp_here_vodka
set "LARP=%VODKA%"
:larp_here
call :kind "%LARP%"
echo  This zip was extracted into %KIND%'s folder:
goto larp_confirm

:larp_found_one
call set "LARP=%%CAND1%%"
call :kind "%LARP%"
echo  Found %KIND%:

:larp_confirm
echo    "%LARP%"
if defined YES goto larp_go
choice /c YNQ /n /m " Install there? Y = yes, N = another folder, Q = quit: "
if errorlevel 3 goto cancelled
if errorlevel 2 goto larp_ask
goto larp_go

:larp_none
echo  Couldn't find larp's, Nerr's, Vodka's, MiniXS's or bandaid's folder by itself.
if defined YES set "RC=1" & goto end
echo  Easiest: open your emulator's launcher or start the game, then run install.bat again and press 1
echo  (a running emulator is found by itself). Or show it where your game is:
goto larp_ask

:larp_choose
echo  Found more than one:
set /a NN=NC
if %NN% GTR 9 set /a NN=9
set /a I=0
:larp_choose_list
set /a I+=1
if %I% GTR %NN% goto larp_choose_ask
call set "P=%%CAND%I%%%"
call :kind "%P%"
echo    [%I%] %KIND%: "%P%"
goto larp_choose_list
:larp_choose_ask
if defined YES goto larp_too_many
echo    [A] all of them   [O] another folder   [Q] quit
set "KEYS=123456789"
call set "KEYS=%%KEYS:~0,%NN%%%"
choice /c %KEYS%AOQ /n /m " Install into which? "
set /a PICK=%ERRORLEVEL%
set /a K_ALL=NN+1, K_OTHER=NN+2
if %PICK% GTR %K_OTHER% goto cancelled
if %PICK%==%K_OTHER% goto larp_ask
if %PICK%==%K_ALL% goto larp_all
call set "LARP=%%CAND%PICK%%%"
goto larp_go

:larp_too_many
echo  Name the folder to use:  install.bat /y "D:\path\to\larp"   (or Nerr's, or Vodka's)
set "RC=1"
goto end

:larp_ask
echo.
echo  Drag the file you start the game with onto this window, then press Enter: its launcher
echo  (vodka-launcher.exe, larp-launcher.exe, Nerr Launcher.exe), larp.exe or vodka.exe, or
echo  series-x.cmd / play.cmd. Or paste the folder it is in:
echo.
echo    larp, GIMZZY's build, larp-amd   the folder with a "bin" folder and series-x.cmd
echo                                     (play.cmd in GIMZZY's build)
echo    Nerr                             the Nerr-Windows-x64 folder (with Nerr Launcher.exe)
echo    Vodka                            the folder with vodka.exe and vodka-launcher.exe
echo    MiniXS                           the folder with MiniXS.exe, or just type: minixs
echo    bandaid                          its folder (the one with series-x.cmd and target)
echo.
echo  How: open the folder in File Explorer, click the address bar at the top (it shows the folder's
echo  path), press Ctrl+C, then click in this window, press Ctrl+V (or right-click) and press Enter.
echo  Nothing is changed until you press Enter. An empty line quits.
echo.
set "P="
set /p "P= File or folder: "
if not defined P goto cancelled
set "P=%P:"=%"
if not defined P goto cancelled
echo.
call :is_minixs "%P%" && goto minixs_given
rem A file dragged in (a launcher, larp.exe, vodka.exe, series-x.cmd, play.cmd): the folder it is in.
call :file_dir P
call :is_larp "%P%" && goto larp_go
call :is_vodka "%P%" && goto larp_given_vodka
call :is_bandaid "%P%" && goto larp_given_bandaid
rem A darner or VIctory folder: the other zip.
set "OTHERZIP="
if exist "%P%\darner*.exe" set "OTHERZIP=1"
for %%X in (victory foxhound oceandrive) do if exist "%P%\%%X*.exe" set "OTHERZIP=1"
if defined OTHERZIP echo  That's darner's, VIctory's, foxhound's or Ocean Drive's folder. Those need the other download,
if defined OTHERZIP echo  Kerosene-%VER%-victory-darner.zip: extract it and run its install.bat.
if defined OTHERZIP set "RC=1" & goto end
echo  There's no bin\larp.exe (runtime\bin\larp.exe for Nerr), vodka.exe, MiniXS.exe or
echo  target\release\bandaid.exe in "%P%".
echo  Paste the folder you start the game from.
echo.
goto larp_ask

:larp_all
set /a J=0
:larp_all_next
set /a J+=1
if %J% GTR %NC% goto finish
call set "LARP=%%CAND%J%%%"
call :install_any "%LARP%"
if "%RC%"=="1" goto finish
goto larp_all_next

:larp_go
call :install_any "%LARP%"
goto finish


rem =================================================================================================
rem  The end
rem =================================================================================================
:finish
echo.
if "%RC%"=="1" goto finish_failed
if %NDONE%==0 goto finish_nothing
echo  Done: Kerosene %VER% is installed.
if %NMOVED% GTR 0 echo  Extra copies moved out so nothing runs twice: %NMOVED% (they're in the Kerosene-backup folder).
if defined NOTE_SRC echo  You extracted the zip into the mods folder. Nothing loads from it there: you can delete "%SRC%" now.
echo  Start the game: a message says "Kerosene ... ready". Controls and help: INSTALL.txt, https://kerosene.gg
if defined FIRST_T if exist "%FIRST_T%\Kerosene\update.bat" echo  To update later, run update.bat: "%FIRST_T%\Kerosene\update.bat"
goto end

:finish_nothing
echo  Nothing was installed.
goto end

:finish_failed
echo  The install stopped. Files changed so far were saved in the Kerosene-backup folder named above.
echo  INSTALL.txt shows how to install by hand. Help: https://kerosene.gg/support/
goto end

:no_files
echo  The Kerosene files aren't next to install.bat.
echo  Extract the whole zip first (right-click it, Extract All...), then run install.bat from the
echo  extracted folder. Running it from inside the zip doesn't work.
set "RC=1"
goto end

:cancelled
echo.
echo  Cancelled. Nothing was changed.
goto end

:updater_copy
echo  This copy of install.bat is the one update.bat uses to find Kerosene on this PC.
echo  To update Kerosene, run update.bat in the Kerosene folder (one folder up). To install, run
echo  install.bat from the extracted zip.
set "RC=1"
goto end

:end
if not defined NOPAUSE echo.
if not defined NOPAUSE pause
endlocal & exit /b %RC%


rem =================================================================================================
rem  For update.bat: /list (every copy of Kerosene on this PC) and /which "<folder>" (the copy a folder means).
rem  Nothing is changed. One line per copy, from :list_print. The layers are found as [1] finds them.
rem =================================================================================================
:list
call :homes
set /a NL=0
if /i "%LISTMODE%"=="which" goto which
call :minixs_found
call :larp_running
call :vodka_running
call :larp_remembered
call :vodka_remembered
call :vodka_launcher_config
call :larp_scan
call :list_add "VIctory / foxhound / Ocean Drive" vd victory "%VIC%\mods"
call :darner_arg
call :list_add darner vd "%DARG%" "%DAR%\mods"
set /a I=0
:list_cands
set /a I+=1
if %I% GTR %NC% goto list_print
call set "P=%%CAND%I%%%"
call :kind "%P%"
if "%KIND%"=="MiniXS" call :list_add MiniXS any minixs "%P%" & goto list_cands
call :list_add "%KIND%" larp "%P%" "%P%\mods"
goto list_cands

:which
set "KS_WHICH=1"
if not defined WANT set "RC=1" & goto list_end
set "W=%WANT%"
if "%W:~-1%"=="\" set "W=%W:~0,-1%"
rem The names install.bat takes work here too.
for %%X in (victory foxhound oceandrive) do if /i "%W%"=="%%X" call :list_add "VIctory / foxhound / Ocean Drive" vd victory "%VIC%\mods" & goto list_print
if /i "%W%"=="darner" call :list_add darner vd darner "%DAR%\mods" & goto list_print
call :is_minixs "%W%" && call :list_add MiniXS any minixs "%LOCALAPPDATA%\larp\mods" && goto list_print
rem A layer's mods folder named: the layer's folder (larp, Nerr's runtime, Vodka, bandaid).
set "WP="
for %%I in ("%W%") do if /i "%%~nxI"=="mods" set "WP=%%~dpI"
if defined WP set "WP=%WP:~0,-1%"
if defined WP call :which_layer "%WP%" && goto list_print
call :which_layer "%W%" && goto list_print
set "DO_V="
set "DO_D="
set "OWNMODS="
call :vd_folder "%W%" >nul
if not "%VDF%"=="ok" set "RC=1" & goto list_end
if defined DO_V call :list_add "VIctory / foxhound / Ocean Drive" vd victory "%VIC%\mods"
call :darner_arg
if defined DO_D call :list_add darner vd "%DARG%" "%DAR%\mods"
if defined OWNMODS call :list_add "mods folder" vd "%OWNMODS%" "%OWNMODS%"
goto list_print

:which_layer
call :is_larp "%~1" && goto which_larp
call :is_vodka "%~1" && goto which_vodka
call :is_bandaid "%~1" && goto which_bandaid
exit /b 1
:which_larp
call :kind "%LARP%"
call :list_add "%KIND%" larp "%LARP%" "%LARP%\mods"
exit /b 0
:which_vodka
call :list_add Vodka larp "%VODKA%" "%VODKA%\mods"
exit /b 0
:which_bandaid
call :kind "%BANDAID%"
call :list_add "%KIND%" larp "%BANDAID%" "%BANDAID%\mods"
exit /b 0

:list_add
set /a NL+=1
set "KSL%NL%=%~1|%~2|%~3|%~4"
exit /b 0

:list_print
powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "$ErrorActionPreference='SilentlyContinue'; function KV($a) { $t=[Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($a)); $m=[regex]::Match($t,'KEROSENE-VERSION:([0-9A-Za-z.+-]+):'); if ($m.Success) { return $m.Groups[1].Value }; $m=[regex]::Match($t,'\x00v(\d+\.\d+\.\d+(?:-[A-Za-z]+\d*)?)\x00'); if ($m.Success) { return $m.Groups[1].Value }; $v=Join-Path (Split-Path -Parent $a) 'Kerosene\version.txt'; if (Test-Path -LiteralPath $v) { $x=Get-Content -LiteralPath $v -TotalCount 1; if ($x) { return ([string]$x).Trim() } }; '?' }; $rows=New-Object Collections.Generic.List[string]; foreach ($e in (Get-ChildItem env: | Where-Object { $_.Name -match '^KSL\d+$' } | Sort-Object { [int]$_.Name.Substring(3) })) { $rows.Add([string]$e.Value) }; $f=Join-Path $env:LOCALAPPDATA 'Kerosene\installs.txt'; if (-not $env:KS_WHICH -and (Test-Path -LiteralPath $f)) { foreach ($l in [IO.File]::ReadAllLines($f)) { $rows.Add($l) } }; $seen=@{}; foreach ($r in $rows) { $p=$r.Split('|'); if ($p.Count -ne 4 -or -not $p[3].Trim()) { continue }; $m=[IO.Path]::GetFullPath($p[3].Trim()).TrimEnd('\'); $k=$m.ToLowerInvariant(); if ($seen.ContainsKey($k)) { continue }; $seen[$k]=1; $a=Join-Path $m 'Kerosene.asi'; $v='-'; if (Test-Path -LiteralPath $a -PathType Leaf) { $v=KV $a } elseif (-not $env:KS_WHICH) { continue }; 'KEROSENE-INSTALL|'+$p[0]+'|'+$p[1]+'|'+$p[2]+'|'+$m+'|'+$v }" 2>nul
:list_end
endlocal & exit /b %RC%


rem =================================================================================================
rem  Subroutines
rem =================================================================================================

rem ---- The emulators' homes. VIC: VIctory's (foxhound and Ocean Drive use it too). DAR: darner's (its mods folder and
rem      darner-settings.txt): %LOCALAPPDATA%\darner, or the DARNER FOLDER picked in darner's F1 menu (DARNER_HOME= in
rem      %LOCALAPPDATA%\darner\folders.txt), or DARNER_HOME set in Windows, which wins. The same for every darner:
rem      darner.exe wherever it is (the game's folder, say) and darner's script launcher. DAR_AUTO keeps it when a
rem      pasted folder names another home. ------------------------------------------------------------------------
:homes
set "VIC=%LOCALAPPDATA%\victory"
set "DAR=%LOCALAPPDATA%\darner"
set "DPICK="
if exist "%LOCALAPPDATA%\darner\folders.txt" for /f "usebackq tokens=1,* delims==" %%A in ("%LOCALAPPDATA%\darner\folders.txt") do if /i "%%A"=="DARNER_HOME" set "DPICK=%%B"
if defined DPICK set "DAR=%DPICK:"=%"
if defined DARNER_HOME set "DAR=%DARNER_HOME:"=%"
if "%DAR:~-1%"=="\" set "DAR=%DAR:~0,-1%"
set "DAR_AUTO=%DAR%"
exit /b 0

rem ---- What to pass to install.bat for darner's home DAR again: darner, or the home's folder when it was pasted ----
:darner_arg
set "DARG=darner"
if /i not "%DAR%"=="%DAR_AUTO%" set "DARG=%DAR%"
exit /b 0

rem ---- Note a folder just installed into in %LOCALAPPDATA%\Kerosene\installs.txt (REC: layer|zip|what to pass to
rem      install.bat; %1 the mods folder), one line per mods folder, for update.bat ------------------------------------
:remember
set "KS_REC=%REC%|%~f1"
powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "try { $d=Join-Path $env:LOCALAPPDATA 'Kerosene'; $f=Join-Path $d 'installs.txt'; New-Item -ItemType Directory -Force -Path $d | Out-Null; $new=$env:KS_REC; $m=$new.Split('|')[3]; $keep=@(); if (Test-Path -LiteralPath $f) { $keep=@([IO.File]::ReadAllLines($f) | Where-Object { $_.Trim() -and ($_.Split('|').Count -eq 4) -and ($_.Split('|')[3] -ne $m) }) }; [IO.File]::WriteAllLines($f, [string[]]($keep + $new)) } catch {}" >nul 2>&1
set "KS_REC="
exit /b 0

rem ---- Install into one mods folder ---------------------------------------------------------------
rem %1 the mods folder   %2 what it's for   %3 the folder Kerosene-backup goes in   %4 the menu key, or ""
:install_mods
set "T=%~f1"
set "BKROOT=%~f3\Kerosene-backup"
set "BK=%BKROOT%\%STAMP%"
echo.
echo  %~2:
echo    "%T%"
set "SAME="
if /i "%T%"=="%SRC%\mods" set "SAME=1"
if not exist "%T%\" mkdir "%T%" 2>nul
if not exist "%T%\" goto im_cant_make
call :in_use "%T%\ViceHook.dll" && goto im_in_use
call :in_use "%T%\Kerosene.asi" && goto im_in_use
rem Second copies of Kerosene: any other .asi with Kerosene's code in it. ViceHook loads every .asi in
rem this folder, so each one would run Kerosene again.
for %%F in ("%T%\*.asi") do call :check_asi "%%~fF"
if "%RC%"=="1" exit /b 1
rem Second copies of ViceHook: the emulator loads every .dll here, and each ViceHook loads the plugins again.
for %%F in ("%T%\*.dll") do call :check_dll "%%~fF"
if "%RC%"=="1" exit /b 1
rem The zip's mods folder copied into the mods folder (mods\mods): nothing in it loads, but it's a second copy.
if exist "%T%\mods\Kerosene.asi" if /i not "%T%\mods"=="%SRC%\mods" call :to_backup "%T%\mods" "a second copy in mods\mods"
if "%RC%"=="1" exit /b 1
for /d %%D in ("%T%\Kerosene-*") do call :stray_zip "%%~fD"
if defined SAME goto im_check
rem Save what gets replaced, then copy.
call :save_file "%T%\Kerosene.asi" "%SRC%\mods\Kerosene.asi"
if "%RC%"=="1" exit /b 1
call :save_file "%T%\ViceHook.dll" "%SRC%\mods\ViceHook.dll"
if "%RC%"=="1" exit /b 1
if exist "%T%\Kerosene\" call :save_dir "%T%\Kerosene"
if "%RC%"=="1" exit /b 1
copy /y "%SRC%\mods\Kerosene.asi" "%T%\Kerosene.asi" >nul 2>&1 || goto im_copy_failed
copy /y "%SRC%\mods\ViceHook.dll" "%T%\ViceHook.dll" >nul 2>&1 || goto im_copy_failed
xcopy /e /i /q /y "%SRC%\mods\Kerosene" "%T%\Kerosene" >nul 2>&1 || goto im_copy_failed
:im_check
fc /b "%SRC%\mods\Kerosene.asi" "%T%\Kerosene.asi" >nul 2>&1 || goto im_copy_failed
fc /b "%SRC%\mods\ViceHook.dll" "%T%\ViceHook.dll" >nul 2>&1 || goto im_copy_failed
if not exist "%T%\Kerosene\banner.png" goto im_copy_failed
echo    Installed: Kerosene.asi, ViceHook.dll and the Kerosene folder.
if exist "%BK%\" echo    Old files saved in "%BK%"
if not "%~4"=="" echo    In game, open the menu with %~4.
rem The version, for update.bat and for you; and this folder in installs.txt, so update.bat finds it again.
> "%T%\Kerosene\version.txt" echo %VER%
if defined REC call :remember "%T%"
if not defined FIRST_T set "FIRST_T=%T%"
set /a NDONE+=1
call :prune
exit /b 0

:im_cant_make
echo    Couldn't make this folder. Is the path right, and can you write there?
set "RC=1"
exit /b 1

:im_in_use
echo    Kerosene or ViceHook here is in use (or read-only). Close the game, then run install.bat again.
set "RC=1"
exit /b 1

:im_copy_failed
echo    Copying failed: is the disk full, or the game still running? Close the game and run install.bat again.
set "RC=1"
exit /b 1

rem ---- Install into one larp folder ---------------------------------------------------------------
rem %1 larp's folder (the one with bin\larp.exe)
:install_larp
if "%~1"=="" set "RC=1" & exit /b 1
set "R=%~f1"
if "%R:~-1%"=="\" set "R=%R:~0,-1%"
set "LD=%R%\bin\xinput1_4.dll"
set "LD_SAME="
rem Nerr: R is Nerr-Windows-x64\runtime; Nerr Launcher.exe is one folder up.
set "NERR="
for %%I in ("%R%\..") do set "NROOT=%%~fI"
if "%NROOT:~-1%"=="\" set "NROOT=%NROOT:~0,-1%"
if exist "%NROOT%\Nerr Launcher.exe" set "NERR=1"
set "REC=larp|larp|%R%"
if defined NERR set "REC=Nerr|larp|%R%"
call :wait_closed larp.exe
if "%RC%"=="1" exit /b 1
call :in_use "%LD%" && goto il_in_use
rem bin\xinput1_4.dll: Kerosene's loader, an older ViceHook loader, or another mod's file of that name?
if not exist "%LD%" goto il_mods
fc /b "%SRC%\bin\xinput1_4.dll" "%LD%" >nul 2>&1 && set "LD_SAME=1"
if defined LD_SAME goto il_mods
if exist "%R%\mods\ViceHookLoader.log" goto il_mods
if exist "%R%\mods\ViceHook.dll" goto il_mods
echo.
echo  "%R%"
echo    bin\xinput1_4.dll is already there and it isn't ViceHook's loader (another mod's?).
echo    Kerosene needs that file. If you go on, the old one is saved in the Kerosene-backup folder.
if defined YES goto il_mods
choice /c YN /n /m "    Replace it? (Y/N) "
if errorlevel 2 goto il_skipped
:il_mods
call :install_mods "%R%\mods" "larp" "%R%" ""
if "%RC%"=="1" exit /b 1
if defined LD_SAME goto il_loader_ok
if /i "%SRC%"=="%R%" goto il_loader_ok
call :save_file "%LD%" "%SRC%\bin\xinput1_4.dll"
if "%RC%"=="1" exit /b 1
copy /y "%SRC%\bin\xinput1_4.dll" "%LD%" >nul 2>&1 || goto im_copy_failed
:il_loader_ok
fc /b "%SRC%\bin\xinput1_4.dll" "%LD%" >nul 2>&1 || goto im_copy_failed
echo    Installed: bin\xinput1_4.dll (the loader that starts ViceHook when larp starts).
call :sdl3_into "%R%\bin" "bin\"
rem Kerosene or ViceHook put where nothing loads them (bin\, or larp's folder itself).
for %%F in ("%R%\bin\Kerosene.asi" "%R%\Kerosene.asi") do if exist "%%~F" call :to_backup "%%~F" "a Kerosene.asi in the wrong folder"
for %%F in ("%R%\bin\ViceHook.dll" "%R%\ViceHook.dll") do if exist "%%~F" call :to_backup "%%~F" "a ViceHook.dll in the wrong folder"
if "%RC%"=="1" exit /b 1
if defined NERR call :nerr_extras
if "%RC%"=="1" exit /b 1
if not defined NERR echo    In game, open the menu with F4 (larp keeps F5 to F10: F5 is its force on-foot toggle).
if not exist "%LOCALAPPDATA%\Kerosene\" mkdir "%LOCALAPPDATA%\Kerosene" 2>nul
> "%LOCALAPPDATA%\Kerosene\installer-larp-folder.txt" echo "%R%"
exit /b 0

:il_in_use
echo.
echo  "%R%"
echo    bin\xinput1_4.dll is in use: close larp, then run install.bat again.
set "RC=1"
exit /b 1

:il_skipped
echo    Skipped this folder; nothing was changed in it.
exit /b 0

rem ---- Double-clicked: how to install. MODE: auto ([1] find it), paste ([2] paste the folder) or quit --------
:start_menu
set "ZIPFOR=VIctory, foxhound, Ocean Drive and darner"
if exist "%SRC%\bin\xinput1_4.dll" set "ZIPFOR=larp (CNF), GIMZZY's larp build, larp-amd, Nerr, Vodka, MiniXS and bandaid"
set "SAID_FOR=1"
echo  This zip is for %ZIPFOR%.
echo  Close the game first. Nothing is changed until you say yes.
echo.
echo  How do you want to install?
echo.
echo    [1] Find my game for me   (recommended)
echo        Looks for your emulator on this PC, shows you what it found and asks before
echo        installing.
if exist "%SRC%\bin\xinput1_4.dll" echo        Not found? Open your emulator's launcher or start the game, then run this again and
if exist "%SRC%\bin\xinput1_4.dll" echo        press 1: an emulator that is running is found by itself.
echo.
echo    [2] I'll show you where my game is
echo        Drag the file you start the game with onto this window and press Enter: its launcher,
echo        its .exe, or series-x.cmd / play.cmd. Or paste the folder it is in. Kerosene then goes
echo        where that emulator loads mods from. Use this if [1] can't find your game or finds the
echo        wrong one.
echo.
echo    [Q] Quit
echo.
choice /c 12Q /n /m " Press 1, 2 or Q: "
if errorlevel 3 set "MODE=quit" & exit /b 0
if errorlevel 2 set "MODE=paste" & exit /b 0
set "MODE=auto"
echo.
exit /b 0

rem ---- A folder for the VIctory / darner zip (pasted, dragged in, or install.bat "<folder>"): where Kerosene goes.
rem      VDF: ok (DO_V, DO_D or OWNMODS set; DSRC for darner's script folder; DAR for a darner home named), minixs,
rem      stop (a larp-style folder: the other zip) or again (not one of ours: said why) ---------------------------
:vd_folder
set "VDF=again"
set "F=%~f1"
if "%F:~-1%"=="\" set "F=%F:~0,-1%"
if not exist "%F%" echo  "%F%" doesn't exist. Check the path (copy it from File Explorer's address bar) and try again.& exit /b 0
rem A file (darner.exe dragged in, say): its folder.
if not exist "%F%\" for %%I in ("%F%") do set "F=%%~dpI"
if "%F:~-1%"=="\" set "F=%F:~0,-1%"
call :is_minixs "%F%"
if not errorlevel 1 set "VDF=minixs" & exit /b 0
rem darner: the folder with darner.exe (it loads mods from its home, not from there), or its source / script folder.
if exist "%F%\.darner-root" set "DSRC=%F%" & set "DO_D=1"
if exist "%F%\darner*.exe" set "DO_D=1"
if exist "%F%\bin\darner*.exe" set "DO_D=1"
if defined DO_D echo  darner: Kerosene goes into darner's mods folder, "%DAR%\mods" (darner.exe loads mods from there).
if defined DO_D set "VDF=ok" & exit /b 0
rem VIctory, foxhound, Ocean Drive: they all load mods from %LOCALAPPDATA%\victory\mods.
for %%X in (victory foxhound oceandrive) do if exist "%F%\%%X*.exe" set "DO_V=1"
if defined DO_V echo  VIctory / foxhound / Ocean Drive: Kerosene goes into "%VIC%\mods" (they load mods from there).
if defined DO_V set "VDF=ok" & exit /b 0
rem The emulators' own folders, or their mods folders.
if /i "%F%"=="%DAR%" set "DO_D=1"
if /i "%F%"=="%DAR%\mods" set "DO_D=1"
if /i "%F%"=="%VIC%" set "DO_V=1"
if /i "%F%"=="%VIC%\mods" set "DO_V=1"
if defined DO_V set "VDF=ok" & exit /b 0
if defined DO_D set "VDF=ok" & exit /b 0
rem A darner home somewhere else (a DARNER FOLDER picked in darner's F1 menu): its darner-settings.txt is in it.
for %%I in ("%F%") do set "FN=%%~nxI"
for %%I in ("%F%\..") do set "FP=%%~fI"
if exist "%F%\darner-settings.txt" set "DAR=%F%" & set "DO_D=1" & set "VDF=ok" & exit /b 0
if /i "%FN%"=="mods" if exist "%FP%\darner-settings.txt" set "DAR=%FP%" & set "DO_D=1" & set "VDF=ok" & exit /b 0
rem Any other mods folder: installed there as it is.
if /i "%FN%"=="mods" set "OWNMODS=%F%" & set "VDF=ok" & exit /b 0
call :is_larp "%F%" && goto vd_folder_larp
call :is_vodka "%F%" && goto vd_folder_larp
call :is_bandaid "%F%" && goto vd_folder_larp
echo  "%F%" isn't a folder this zip installs into: there's no darner.exe, victory.exe, foxhound.exe
echo  or OceanDrive.exe in it, and it isn't a mods folder. Paste the folder you start the game from.
exit /b 0
:vd_folder_larp
echo  "%F%" is larp's, Nerr's, Vodka's or bandaid's folder. Those need the other download,
echo  Kerosene-%VER%-larp.zip: extract it and run its install.bat.
set "VDF=stop"
exit /b 0

rem ---- darner: turn its mods folder on (DARNER_MODS=1 in darner-settings.txt) ----------------------------
rem Since darner v2026.12.08.01 the mods folder loads only with DARNER_MODS=1, which darner reads from
rem darner-settings.txt in its home (the folder given: %LOCALAPPDATA%\darner, or DARNER_HOME) or from --set; a Windows environment
rem variable doesn't work (darner clears its own at start). Kerosene issue #60, confirmed on v2026.12.08.01. The
rem line is added (or a DARNER_MODS line set to 1) and a DARNER_NO_MODS line (it keeps mods off in later darner
rem builds) taken out; every other line is kept as it was and the old file saved in the backup folder (%%2). A missing
rem file is made with that line and a settings version line (DARNER_MENU_SETTINGS_VERSION=3: its .before-v3 backup says 3),
rem so its one-time reset of older files doesn't take the line out again. Older darner versions ignore both lines.
:darner_mods
set "DSET=%~f1\darner-settings.txt"
set "KS_DSET=%DSET%"
set "KS_DBK=%~2"
set "DM="
for /f "delims=" %%R in ('powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "try { $f=$env:KS_DSET; $lf=[string][char]10; $crlf=[string][char]13+$lf; $ex=Test-Path -LiteralPath $f; $t=''; if ($ex) { $t=[IO.File]::ReadAllText($f) }; $nl=$crlf; if ($t.Length -gt 0 -and -not $t.Contains($crlf)) { $nl=$lf }; $keep=New-Object Collections.Generic.List[string]; $n=0; $on=0; $nm=0; foreach ($l in $t.Replace($crlf,$lf).Split([char]10)) { $k=$l.Trim(); $e=$k.IndexOf('='); $key=''; if ($e -gt 0) { $key=$k.Substring(0,$e).Trim() }; if ($key -ieq 'DARNER_MODS') { $n++; if ($k.Substring($e+1).Trim() -eq '1') { $on++ } } elseif ($key -ieq 'DARNER_NO_MODS') { $nm++ } else { $keep.Add($l) } }; if ($n -eq 1 -and $on -eq 1 -and $nm -eq 0) { 'on'; exit }; while ($keep.Count -gt 0 -and $keep[$keep.Count-1].Trim() -eq '') { $keep.RemoveAt($keep.Count-1) }; if (-not $ex) { $keep.Add('DARNER_MENU_SETTINGS_VERSION=3') }; $keep.Add('DARNER_MODS=1'); if ($ex) { New-Item -ItemType Directory -Force -Path $env:KS_DBK | Out-Null; Copy-Item -LiteralPath $f -Destination (Join-Path $env:KS_DBK 'darner-settings.txt') -Force } else { New-Item -ItemType Directory -Force -Path (Split-Path -Parent $f) | Out-Null }; [IO.File]::WriteAllText($f, ($keep -join $nl) + $nl, (New-Object Text.UTF8Encoding($false))); if (-not $ex) { 'made' } elseif ($n -gt 0 -or $nm -gt 0) { 'set' } else { 'added' } } catch { 'fail' }" 2^>nul') do set "DM=%%R"
set "KS_DSET="
if "%DM%"=="on" echo    darner's mods folder is on: DARNER_MODS=1 is in "%DSET%"
if "%DM%"=="on" exit /b 0
if "%DM%"=="added" echo    Turned darner's mods folder on: added DARNER_MODS=1 to "%DSET%"
if "%DM%"=="set" echo    Turned darner's mods folder on: DARNER_MODS=1 in "%DSET%" (a DARNER_MODS or DARNER_NO_MODS line that kept it off is gone)
if "%DM%"=="made" echo    Turned darner's mods folder on: made "%DSET%" with DARNER_MODS=1
if "%DM%"=="added" goto dm_done
if "%DM%"=="set" goto dm_done
if "%DM%"=="made" goto dm_done
echo    Couldn't turn darner's mods folder on by itself. darner v2026.12.08.01 and newer load mods only
echo    with it: with darner closed, add this line to "%DSET%"
echo      DARNER_MODS=1
echo    or start darner with:  darner.exe --set DARNER_MODS=1
exit /b 0
:dm_done
echo    (darner v2026.12.08.01 and newer load mods only with it; older versions ignore it.)
if not "%DM%"=="made" echo    The old file is saved in "%KS_DBK%"
echo    If a darner update resets its settings and Kerosene stops loading, run install.bat again.
exit /b 0

rem ---- Nerr only: notes, and Kerosene copied by hand into Nerr's own folder (nothing loads it there) ---
:nerr_extras
if /i "%SRC%"=="%NROOT%" goto nerr_notes
for %%F in ("%NROOT%\mods\Kerosene.asi" "%NROOT%\mods\ViceHook.dll" "%NROOT%\mods\Kerosene") do if exist "%%~F" call :to_backup "%%~F" "a copy in Nerr's own folder, where nothing loads it,"
if "%RC%"=="1" exit /b 1
if exist "%NROOT%\bin\xinput1_4.dll" fc /b "%SRC%\bin\xinput1_4.dll" "%NROOT%\bin\xinput1_4.dll" >nul 2>&1 && call :to_backup "%NROOT%\bin\xinput1_4.dll" "a loader in Nerr's own folder, where nothing loads it,"
if "%RC%"=="1" exit /b 1
:nerr_notes
echo    Nerr: Kerosene is in its runtime folder. Start the game from Nerr Launcher as usual.
echo    In game, open the menu with F5 (Nerr keeps F1 to F4 for its panels, F7 for Menyoo, F9 for the mouse).
echo    Ghost Observer is on Home there; change keys in Kerosene's Settings, Hotkeys.
if /i "%SRC%"=="%NROOT%" echo    You extracted the zip into Nerr's own folder: the bin and mods folders it made there aren't used.
set "NM="
findstr /r /i /c:"^ *load_mods *= *on" /c:"^ *load_mods *= *1" /c:"^ *load_mods *= *true" "%R%\options.ini" >nul 2>&1 && set "NM=1"
for /d %%T in ("%R%\data\*") do findstr /r /i /c:"^ *load_mods *= *on" /c:"^ *load_mods *= *1" /c:"^ *load_mods *= *true" "%%~fT\settings.ini" >nul 2>&1 && set "NM=1"
if defined NM echo    Note: Nerr's own "Load local DLL and ASI mods" is on. Kerosene doesn't need it: turn it off in Nerr Launcher or F1, or Kerosene may load twice.
exit /b 0

rem ---- Is %1 larp's folder (or its bin folder, or Nerr's folder)? Sets LARP to larp's folder. -------
:is_larp
if "%~1"=="" exit /b 1
set "P=%~f1"
if "%P:~-1%"=="\" set "P=%P:~0,-1%"
if exist "%P%\bin\larp*.exe" goto is_larp_yes
rem Nerr: its folder has runtime\bin\larp.exe; Kerosene goes into runtime (laid out like larp's folder).
if exist "%P%\runtime\bin\larp*.exe" set "P=%P%\runtime" & goto is_larp_yes
if not exist "%P%\larp*.exe" exit /b 1
for %%I in ("%P%") do set "PN=%%~nxI"
if /i not "%PN%"=="bin" exit /b 1
for %%I in ("%P%\..") do set "P=%%~fI"
if "%P:~-1%"=="\" set "P=%P:~0,-1%"
:is_larp_yes
set "LARP=%P%"
exit /b 0

rem ---- Is %1 bandaid's folder? bandaid (dasidk/bandaid) is a fork of larp run from its source folder: its program
rem      is target\release\bandaid.exe (series-x.cmd starts it), beside the source's .larp-root. larp itself built
rem      from source runs the same way (target\release\larp.exe). Takes the source folder, target, target\release or
rem      the .exe itself. Sets BANDAID to the folder with the program (target\release). ---------------------------
:is_bandaid
if "%~1"=="" exit /b 1
set "BP=%~f1"
if "%BP:~-1%"=="\" set "BP=%BP:~0,-1%"
if exist "%BP%\" goto is_bandaid_dir
rem A file: the program itself (dragged onto the window).
if /i not "%~x1"==".exe" exit /b 1
set "BP=%~dp1"
set "BP=%BP:~0,-1%"
:is_bandaid_dir
if exist "%BP%\target\release\bandaid*.exe" set "BP=%BP%\target\release" & goto is_bandaid_yes
if exist "%BP%\release\bandaid*.exe" set "BP=%BP%\release" & goto is_bandaid_yes
if exist "%BP%\bandaid*.exe" goto is_bandaid_yes
if exist "%BP%\.larp-root" if exist "%BP%\target\release\larp*.exe" set "BP=%BP%\target\release" & goto is_bandaid_yes
if exist "%BP%\larp*.exe" if exist "%BP%\..\..\.larp-root" goto is_bandaid_yes
exit /b 1
:is_bandaid_yes
set "BANDAID=%BP%"
exit /b 0

rem ---- Install into bandaid (or larp built from source) -----------------------------------------------
rem %1 the folder with the program (target\release). Laid out like Vodka: no bin folder, so the zip's
rem bin\xinput1_4.dll goes beside the program and mods\ next to it (the loader looks in the folder above first, then
rem in its own mods\). bandaid reads PlayStation pads itself; SDL3.dll goes in only when there is none, as for Vodka.
rem A "cargo clean" deletes target\ and Kerosene with it: run install.bat again after one.
:install_bandaid
if "%~1"=="" set "RC=1" & exit /b 1
set "R=%~f1"
if "%R:~-1%"=="\" set "R=%R:~0,-1%"
set "LD=%R%\xinput1_4.dll"
set "LD_SAME="
call :kind "%R%"
set "REC=%KIND%|larp|%R%"
call :wait_closed bandaid.exe bandaid-launcher.exe
if "%RC%"=="1" exit /b 1
if "%KIND%"=="larp (built from source)" call :wait_closed larp.exe
if "%RC%"=="1" exit /b 1
call :in_use "%LD%" && goto ib_in_use
if not exist "%LD%" goto ib_mods
fc /b "%SRC%\bin\xinput1_4.dll" "%LD%" >nul 2>&1 && set "LD_SAME=1"
if defined LD_SAME goto ib_mods
if exist "%R%\mods\ViceHookLoader.log" goto ib_mods
if exist "%R%\mods\ViceHook.dll" goto ib_mods
echo.
echo  "%R%"
echo    xinput1_4.dll is already there and it isn't ViceHook's loader (another mod's?).
echo    Kerosene needs that file. If you go on, the old one is saved in the Kerosene-backup folder.
if defined YES goto ib_mods
choice /c YN /n /m "    Replace it? (Y/N) "
if errorlevel 2 goto il_skipped
:ib_mods
call :install_mods "%R%\mods" "%KIND%" "%R%" ""
if "%RC%"=="1" exit /b 1
if defined LD_SAME goto ib_loader_ok
call :save_file "%LD%" "%SRC%\bin\xinput1_4.dll"
if "%RC%"=="1" exit /b 1
copy /y "%SRC%\bin\xinput1_4.dll" "%LD%" >nul 2>&1 || goto im_copy_failed
:ib_loader_ok
fc /b "%SRC%\bin\xinput1_4.dll" "%LD%" >nul 2>&1 || goto im_copy_failed
echo    Installed: xinput1_4.dll beside the program (the zip's bin\xinput1_4.dll: it has no bin folder, it
echo    loads the copy beside it).
call :sdl3_into "%R%" ""
for %%I in ("%R%\..") do set "UP=%%~fI"
if "%UP:~-1%"=="\" set "UP=%UP:~0,-1%"
if /i not "%UP%"=="%R%" if exist "%UP%\mods\ViceHook.dll" echo    Note: there's another ViceHook.dll in "%UP%\mods". The loader starts that one first: take it out.
echo    In game, open the menu with F4 (%KIND% keeps F5 to F10 as larp does).
echo    Note: "cargo clean" deletes target\ and Kerosene with it; run install.bat again after one.
if not exist "%LOCALAPPDATA%\Kerosene\" mkdir "%LOCALAPPDATA%\Kerosene" 2>nul
> "%LOCALAPPDATA%\Kerosene\installer-larp-folder.txt" echo "%R%"
exit /b 0
:ib_in_use
echo.
echo  "%R%"
echo    xinput1_4.dll is in use: close the game, then run install.bat again.
set "RC=1"
exit /b 1

rem ---- Install into one Vodka folder --------------------------------------------------------------
rem %1 Vodka's folder (the one with vodka.exe; bin\ when Vodka runs from a bin folder)
:install_vodka
if "%~1"=="" set "RC=1" & exit /b 1
set "R=%~f1"
if "%R:~-1%"=="\" set "R=%R:~0,-1%"
set "LD=%R%\xinput1_4.dll"
set "LD_SAME="
set "REC=Vodka|larp|%R%"
call :wait_closed vodka.exe
if "%RC%"=="1" exit /b 1
rem Vodka releases before the rename ran as larp.exe (beside vodka-launcher.exe).
if not exist "%R%\vodka.exe" call :wait_closed larp.exe
if "%RC%"=="1" exit /b 1
call :in_use "%LD%" && goto iv_in_use
rem xinput1_4.dll: Kerosene's loader, an older ViceHook loader, or another mod's file of that name?
rem (Vodka itself doesn't ship one: it uses Windows' own.)
if not exist "%LD%" goto iv_mods
fc /b "%SRC%\bin\xinput1_4.dll" "%LD%" >nul 2>&1 && set "LD_SAME=1"
if defined LD_SAME goto iv_mods
if exist "%R%\mods\ViceHookLoader.log" goto iv_mods
if exist "%R%\mods\ViceHook.dll" goto iv_mods
echo.
echo  "%R%"
echo    xinput1_4.dll is already there and it isn't ViceHook's loader (another mod's?).
echo    Kerosene needs that file. If you go on, the old one is saved in the Kerosene-backup folder.
if defined YES goto iv_mods
choice /c YN /n /m "    Replace it? (Y/N) "
if errorlevel 2 goto iv_skipped
:iv_mods
call :install_mods "%R%\mods" "Vodka" "%R%" ""
if "%RC%"=="1" exit /b 1
if defined LD_SAME goto iv_loader_ok
call :save_file "%LD%" "%SRC%\bin\xinput1_4.dll"
if "%RC%"=="1" exit /b 1
copy /y "%SRC%\bin\xinput1_4.dll" "%LD%" >nul 2>&1 || goto im_copy_failed
:iv_loader_ok
fc /b "%SRC%\bin\xinput1_4.dll" "%LD%" >nul 2>&1 || goto im_copy_failed
echo    Installed: xinput1_4.dll beside vodka.exe (the zip's bin\xinput1_4.dll: Vodka has no bin folder,
echo    it loads the copy beside vodka.exe).
call :sdl3_into "%R%" ""
if /i "%SRC%"=="%R%" echo    You extracted the zip into Vodka's folder: the bin folder it made there isn't used.
rem Kerosene or ViceHook put where nothing loads them (Vodka's folder itself, a bin folder beside it).
for %%F in ("%R%\Kerosene.asi" "%R%\bin\Kerosene.asi") do if exist "%%~F" call :to_backup "%%~F" "a Kerosene.asi in the wrong folder"
for %%F in ("%R%\ViceHook.dll" "%R%\bin\ViceHook.dll") do if exist "%%~F" call :to_backup "%%~F" "a ViceHook.dll in the wrong folder"
if "%RC%"=="1" exit /b 1
rem The loader looks in the folder above for mods\ViceHook.dll first (that's larp's layout): one there
rem would start instead of this one.
for %%I in ("%R%\..") do set "UP=%%~fI"
if "%UP:~-1%"=="\" set "UP=%UP:~0,-1%"
if /i not "%UP%"=="%R%" if exist "%UP%\mods\ViceHook.dll" call :vodka_up_warning
echo    In game, open the menu with F4 (Vodka keeps F5 to F10 for its own keys).
if not exist "%LOCALAPPDATA%\Kerosene\" mkdir "%LOCALAPPDATA%\Kerosene" 2>nul
> "%LOCALAPPDATA%\Kerosene\installer-vodka-folder.txt" echo "%R%"
exit /b 0

:vodka_up_warning
echo.
echo    Note: there's another ViceHook.dll in "%UP%\mods" (the folder above Vodka's).
echo    The loader starts that one, not this install, so Kerosene may be an older copy or not start.
echo    Move Vodka's folder out of "%UP%", or take that mods folder out of it. Nothing was changed there.
exit /b 0

:iv_in_use
echo.
echo  "%R%"
echo    xinput1_4.dll is in use: close Vodka, then run install.bat again.
set "RC=1"
exit /b 1

:iv_skipped
echo    Skipped this folder; nothing was changed in it.
exit /b 0

rem ---- SDL 3 for the layer, only where there is none -------------------------------------------------
rem %1 the folder the layer loads SDL3.dll from (larp's bin, the folder with vodka.exe)   %2 how to name it ("bin\")
rem larp reads PlayStation, Switch and most other pads through SDL3.dll, which plain larp's package lacks (its forks
rem ship their own). The zip's copy (sdl3\SDL3.dll, SDL 3.4.22) goes in only when there is no SDL3.dll at all: a layer's
rem own, whatever its version, stays. Nothing is replaced, so nothing goes to the backup.
:sdl3_into
if not exist "%SRC%\sdl3\SDL3.dll" exit /b 0
if exist "%~1\SDL3.dll" goto sdl3_have
if /i "%~f1"=="%SRC%\sdl3" exit /b 0
copy /y "%SRC%\sdl3\SDL3.dll" "%~1\SDL3.dll" >nul 2>&1 || goto sdl3_failed
fc /b "%SRC%\sdl3\SDL3.dll" "%~1\SDL3.dll" >nul 2>&1 || goto sdl3_failed
echo    Installed: %~2SDL3.dll (SDL 3; there was none), so the layer reads PlayStation, Switch and other pads.
exit /b 0
:sdl3_have
fc /b "%SRC%\sdl3\SDL3.dll" "%~1\SDL3.dll" >nul 2>&1 && exit /b 0
echo    Kept the layer's own %~2SDL3.dll.
exit /b 0
:sdl3_failed
echo    Couldn't copy SDL3.dll to %~2 (only PlayStation and Switch pads in the game need it; Kerosene's menu reads them
echo    anyway). The rest is installed.
exit /b 0

rem ---- Install into one folder :is_larp or :is_vodka found ------------------------------------------
:install_any
call :kind "%~1"
if "%KIND%"=="Vodka" goto install_any_vodka
if "%KIND%"=="MiniXS" goto install_any_minixs
if "%KIND%"=="bandaid" goto install_any_bandaid
if "%KIND%"=="larp (built from source)" goto install_any_bandaid
call :install_larp "%~1"
exit /b
:install_any_minixs
call :install_minixs
exit /b
:install_any_vodka
call :install_vodka "%~1"
exit /b
:install_any_bandaid
call :install_bandaid "%~1"
exit /b

rem ---- Which one is folder %1 (as :is_larp, :is_vodka, :is_bandaid and :minixs_found set it)? Sets KIND: larp,
rem      Nerr, Vodka, bandaid, larp (built from source) or MiniXS (MiniXS's entry in the list is its mods folder, %LOCALAPPDATA%\larp\mods). ----
:kind
set "KIND=larp"
if /i "%~f1"=="%LOCALAPPDATA%\larp\mods" set "KIND=MiniXS" & exit /b 0
if exist "%~1\vodka.exe" set "KIND=Vodka" & exit /b 0
if exist "%~1\bandaid*.exe" set "KIND=bandaid" & exit /b 0
if exist "%~1\larp*.exe" if exist "%~1\..\..\.larp-root" set "KIND=larp (built from source)" & exit /b 0
if exist "%~1\larp.exe" if exist "%~1\vodka-launcher.exe" set "KIND=Vodka" & exit /b 0
for %%I in ("%~1\..") do if exist "%%~fI\Nerr Launcher.exe" set "KIND=Nerr"
exit /b 0

rem ---- MiniXS ---------------------------------------------------------------------------------------
rem MiniXS is a fork of larp (MiniXS.exe, usually beside the game's own files). Unlike larp it loads the mods in
rem %LOCALAPPDATA%\larp\mods itself (as VIctory does with victory\mods), so it needs no xinput1_4.dll loader: only
rem ViceHook.dll, Kerosene.asi and the Kerosene folder go there. Kerosene runs as larp under it (menu on F4: F5 is MiniXS's force on-foot).
rem (larp itself keeps its cache and settings in %LOCALAPPDATA%\larp too, but makes no mods folder there.)
:install_minixs
set "REC=MiniXS|any|minixs"
call :wait_closed MiniXS.exe
if "%RC%"=="1" exit /b 1
call :install_mods "%LOCALAPPDATA%\larp\mods" "MiniXS" "%LOCALAPPDATA%\larp" "F4 (MiniXS keeps F1, F3, F5 to F8, F10 and F12 for its own keys)"
if "%RC%"=="1" exit /b 1
rem A loader left beside MiniXS.exe (copied there from the larp zip) would load ViceHook a second time if the folder
rem above it had mods\ViceHook.dll; MiniXS doesn't need it.
if defined MINIXS_EXE_DIR if exist "%MINIXS_EXE_DIR%\xinput1_4.dll" fc /b "%SRC%\bin\xinput1_4.dll" "%MINIXS_EXE_DIR%\xinput1_4.dll" >nul 2>&1 && echo    Note: there's a copy of the larp loader (xinput1_4.dll) beside MiniXS.exe. MiniXS doesn't need it: you can delete it.
exit /b 0

rem ---- Is %1 MiniXS? (the word minixs, MiniXS.exe or its folder, or %LOCALAPPDATA%\larp or larp\mods) ------------
:is_minixs
set "MINIXS_EXE_DIR="
if "%~1"=="" exit /b 1
if /i "%~1"=="minixs" exit /b 0
if /i "%~nx1"=="MiniXS.exe" set "MINIXS_EXE_DIR=%~dp1" & exit /b 0
if exist "%~f1\MiniXS.exe" set "MINIXS_EXE_DIR=%~f1" & exit /b 0
if /i "%~f1"=="%LOCALAPPDATA%\larp\mods" exit /b 0
if /i "%~f1"=="%LOCALAPPDATA%\larp" exit /b 0
exit /b 1

rem ---- MiniXS used on this PC? It makes %LOCALAPPDATA%\larp\mods (larp doesn't); or MiniXS runs now. Adds its
rem      mods folder to the list. ---------------------------------------------------------------------------
:minixs_found
if exist "%LOCALAPPDATA%\larp\mods\" call :add_cand "%LOCALAPPDATA%\larp\mods" & exit /b 0
if defined KEROSENE_LARP_SEARCH exit /b 0
tasklist /nh /fi "imagename eq MiniXS.exe" 2>nul | find /i "MiniXS.exe" >nul && call :add_cand "%LOCALAPPDATA%\larp\mods"
exit /b 0

rem ---- Is %1 Vodka's folder (or vodka.exe, or a folder with bin\vodka.exe)? Sets VODKA to the folder
rem      with vodka.exe in it. An older Vodka runs as larp.exe beside vodka-launcher.exe. -------------
:is_vodka
if "%~1"=="" exit /b 1
set "VP=%~f1"
if "%VP:~-1%"=="\" set "VP=%VP:~0,-1%"
if exist "%VP%\" goto is_vodka_dir
rem A file: vodka.exe itself (dragged onto the window)
if /i not "%~nx1"=="vodka.exe" exit /b 1
set "VP=%~dp1"
set "VP=%VP:~0,-1%"
:is_vodka_dir
if exist "%VP%\vodka.exe" goto is_vodka_yes
if exist "%VP%\larp.exe" if exist "%VP%\vodka-launcher.exe" goto is_vodka_yes
if not exist "%VP%\bin\vodka.exe" exit /b 1
set "VP=%VP%\bin"
:is_vodka_yes
set "VODKA=%VP%"
exit /b 0

rem ---- Add the Vodka folder :is_vodka just found to the list ----------------------------------------
:add_vodka
call :add_cand "%VODKA%"
exit /b 0

rem ---- The folder Vodka's launcher plays from (launcher-config.json: paths.larpExe) ------------------
:vodka_launcher_config
if defined KEROSENE_LARP_SEARCH exit /b 0
for /f "delims=" %%P in ('powershell -NoProfile -NonInteractive -Command "foreach ($f in @((Join-Path $env:APPDATA 'app.skuza.vodka\launcher-config.json'), 'F:\UserData\larp-launcher\launcher-config.json')) { if (Test-Path -LiteralPath $f) { try { (Get-Content -Raw -LiteralPath $f | ConvertFrom-Json).paths.larpExe } catch {} } }" 2^>nul') do call :vodka_from_exe "%%P"
exit /b 0
:vodka_from_exe
if "%~1"=="" exit /b 0
call :is_vodka "%~dp1." && call :add_vodka
exit /b 0

rem ---- Vodka (or its launcher) running now? Its path names its folder. ------------------------------
:vodka_running
if defined KEROSENE_LARP_SEARCH exit /b 0
for /f "delims=" %%P in ('powershell -NoProfile -NonInteractive -Command "(Get-Process -Name 'vodka*','larp*' -ErrorAction SilentlyContinue).Path" 2^>nul') do call :vodka_from_exe "%%P"
exit /b 0

rem ---- The Vodka folder used last time --------------------------------------------------------------
:vodka_remembered
set "MEMO=%LOCALAPPDATA%\Kerosene\installer-vodka-folder.txt"
if not exist "%MEMO%" exit /b 0
set "M="
set /p M=<"%MEMO%"
if not defined M exit /b 0
set "M=%M:"=%"
if not defined M exit /b 0
call :is_vodka "%M%" && call :add_vodka
exit /b 0

rem ---- Add the folder :is_bandaid just found (BANDAID is read here, after :is_bandaid set it) -----------
:add_bandaid
call :add_cand "%BANDAID%"
exit /b 0

rem ---- Add the larp folder :is_larp just found to the list (LARP is read here, after :is_larp set it) --
:add_larp
call :add_cand "%LARP%"
exit /b 0

rem ---- Add a larp folder to the list, once ---------------------------------------------------------
:add_cand
if "%~1"=="" exit /b 0
set "NEW=%~f1"
if "%NEW:~-1%"=="\" set "NEW=%NEW:~0,-1%"
set /a I=0
:add_cand_loop
set /a I+=1
if %I% GTR %NC% goto add_cand_new
call set "OLD=%%CAND%I%%%"
if /i "%OLD%"=="%NEW%" exit /b 0
goto add_cand_loop
:add_cand_new
set /a NC+=1
set "CAND%NC%=%NEW%"
exit /b 0

rem ---- %1 names a variable holding a path: a file (a launcher, an .exe, a .cmd dragged in) becomes the folder it is
rem      in; a folder or anything else stays as it is. ------------------------------------------------------------
:file_dir
call set "FD=%%%~1%%"
if not defined FD exit /b 0
if not exist "%FD%" exit /b 0
if exist "%FD%\" exit /b 0
for %%I in ("%FD%") do set "FD=%%~dpI"
if "%FD:~-1%"=="\" set "FD=%FD:~0,-1%"
set "%~1=%FD%"
exit /b 0

rem ---- larp, a larp launcher (larp-dilih's larp-launcher.exe) or Nerr's launcher running now? Its path names its
rem      folder. ---------------------------------------------------------------------------------------------------
:larp_running
if defined KEROSENE_LARP_SEARCH exit /b 0
for /f "delims=" %%P in ('powershell -NoProfile -NonInteractive -Command "(Get-Process -Name 'larp*','bandaid*','Nerr*' -ErrorAction SilentlyContinue).Path" 2^>nul') do call :larp_running_one "%%P"
exit /b 0
:larp_running_one
call :is_larp "%~dp1." && call :add_larp && exit /b 0
call :is_bandaid "%~1" && call :add_bandaid
exit /b 0

rem ---- The larp folder used last time --------------------------------------------------------------
:larp_remembered
set "MEMO=%LOCALAPPDATA%\Kerosene\installer-larp-folder.txt"
if not exist "%MEMO%" exit /b 0
set "M="
set /p M=<"%MEMO%"
if not defined M exit /b 0
set "M=%M:"=%"
if not defined M exit /b 0
call :is_larp "%M%" && call :add_larp && exit /b 0
call :is_bandaid "%M%" && call :add_bandaid
exit /b 0

rem ---- Look for bin\larp.exe, Nerr's runtime\bin\larp.exe, Vodka's vodka.exe and bandaid's target\release\bandaid.exe: Desktop, Downloads, Documents, Games, your user folder, and the top
rem      three folder levels of every fixed drive (not Windows, Program Files, ProgramData or Users). ----
:larp_scan
if defined KEROSENE_LARP_SEARCH goto larp_scan_custom
for %%R in ("%USERPROFILE%\Desktop" "%USERPROFILE%\Downloads" "%USERPROFILE%\Documents" "%USERPROFILE%\Games") do if exist "%%~R\" call :scan "%%~R" 3
if defined OneDrive for %%R in ("%OneDrive%\Desktop" "%OneDrive%\Documents") do if exist "%%~R\" call :scan "%%~R" 3
if exist "%USERPROFILE%\" call :scan "%USERPROFILE%" 1
set "DRIVES="
for /f "delims=" %%D in ('powershell -NoProfile -NonInteractive -Command "foreach ($d in [IO.DriveInfo]::GetDrives()) { if ($d.DriveType -eq 'Fixed' -and $d.IsReady) { $d.Name } }" 2^>nul') do set "DRIVES=1" & call :scan "%%D" 3
if not defined DRIVES if exist "%SystemDrive%\" call :scan "%SystemDrive%\" 3
exit /b 0
:larp_scan_custom
for %%R in ("%KEROSENE_LARP_SEARCH:;=" "%") do if exist "%%~R\" call :scan "%%~R" 3
exit /b 0

:scan
if exist "%~1\bin\larp*.exe" call :add_cand "%~1"
if exist "%~1\target\release\bandaid*.exe" call :add_cand "%~1\target\release"
if exist "%~1\.larp-root" if exist "%~1\target\release\larp*.exe" call :add_cand "%~1\target\release"
if exist "%~1\bandaid*.exe" call :add_cand "%~1"
if exist "%~1\runtime\bin\larp*.exe" call :add_cand "%~1\runtime"
call :is_vodka "%~1" && call :add_vodka
if "%~2"=="0" exit /b 0
set /a SD=%~2-1
for /d %%S in ("%~1\*") do call :scan_dir "%%~fS" %SD%
exit /b 0
:scan_dir
for %%X in (Windows "Program Files" "Program Files (x86)" ProgramData Users AppData "$Recycle.Bin" "System Volume Information" Recovery PerfLogs WinSxS node_modules Kerosene-backup target .git) do if /i "%~nx1"=="%%~X" exit /b 0
call :scan "%~1" %~2
exit /b 0

rem ---- A second copy of Kerosene? (an .asi other than Kerosene.asi with Kerosene's code in it) --------
:check_asi
if /i "%~nx1"=="Kerosene.asi" exit /b 0
findstr /m /l /c:"Despawn Previous" "%~1" >nul 2>&1 || exit /b 0
set "IS="
findstr /m /l /c:"[Kerosene] " "%~1" >nul 2>&1 && set "IS=1"
findstr /m /l /c:"[ViceVI]" "%~1" >nul 2>&1 && set "IS=1"
if not defined IS exit /b 0
call :to_backup "%~1" "a second copy of Kerosene"
exit /b 0

rem ---- A second copy of ViceHook? (a .dll other than ViceHook.dll with ViceHook's code in it) ---------
:check_dll
if /i "%~nx1"=="ViceHook.dll" exit /b 0
findstr /m /l /c:"no .asi plugins in the ViceHook folder" "%~1" >nul 2>&1 || exit /b 0
call :to_backup "%~1" "a second copy of ViceHook"
exit /b 0

rem ---- A whole extracted Kerosene zip inside the mods folder: nothing loads from it ----------------
:stray_zip
if not exist "%~1\mods\Kerosene.asi" exit /b 0
if /i "%~f1"=="%SRC%" set "NOTE_SRC=1" & exit /b 0
echo    Note: "%~nx1" here is an extracted Kerosene zip. Nothing loads from it: you can delete it.
exit /b 0

rem ---- Move a file or folder into this install's backup folder --------------------------------------
:to_backup
call :make_backup || exit /b 1
set "DEST=%BK%\%~nx1"
if exist "%DEST%" set "DEST=%BK%\%~n1-%RANDOM%%~x1"
move /y "%~1" "%DEST%" >nul 2>&1 || goto to_backup_failed
echo    Moved %~2 out: "%~nx1"
set /a NMOVED+=1
exit /b 0
:to_backup_failed
echo    Couldn't move "%~1" (in use?). Close the game and run install.bat again.
set "RC=1"
exit /b 1

rem ---- Save a copy of a file about to be replaced (unless it's the same file) ---------------------
:save_file
if not exist "%~1" exit /b 0
fc /b "%~1" "%~2" >nul 2>&1 && exit /b 0
call :make_backup || exit /b 1
copy /y "%~1" "%BK%\%~nx1" >nul 2>&1 && exit /b 0
echo    Couldn't save a copy of "%~1", so it wasn't replaced.
set "RC=1"
exit /b 1

:save_dir
call :make_backup || exit /b 1
xcopy /e /i /q /y "%~1" "%BK%\%~nx1" >nul 2>&1 && exit /b 0
echo    Couldn't save a copy of "%~1", so it wasn't replaced.
set "RC=1"
exit /b 1

:make_backup
if exist "%BK%\" exit /b 0
mkdir "%BK%" 2>nul
if exist "%BK%\" exit /b 0
echo    Couldn't make the backup folder "%BK%", so nothing here was changed.
set "RC=1"
exit /b 1

rem ---- Keep the newest 3 backups (only folders this installer named) --------------------------------
:prune
if not exist "%BKROOT%\" exit /b 0
for /f "skip=3 delims=" %%D in ('dir /b /ad /o-n "%BKROOT%\20??-??-??_*" 2^>nul') do rd /s /q "%BKROOT%\%%D" 2>nul
exit /b 0

rem ---- Is a file in use? (errorlevel 0: yes) ------------------------------------------------------
:in_use
if not exist "%~1" exit /b 1
2>nul (>>"%~1" (call )) && exit /b 1
exit /b 0

rem ---- Wait until none of these programs runs -------------------------------------------------------
:wait_closed
set "RUNNING="
for %%E in (%*) do tasklist /nh /fi "imagename eq %%~E" 2>nul | find /i "%%~E" >nul && set "RUNNING=%%~E"
if not defined RUNNING exit /b 0
echo.
echo  %RUNNING% is running. Close the game first: its files can't be replaced while it runs.
if defined YES set "RC=1" & exit /b 1
echo  Close it, then press a key here to go on (or close this window to stop).
pause >nul
goto wait_closed
