@echo off
rem =================================================================================================
rem  Kerosene {VERSION} - updater
rem
rem  Double-click this file to update Kerosene on this PC to the newest release. Close the game first.
rem
rem  What it does, and nothing else:
rem   - finds every copy of Kerosene the way install.bat [1] finds your layers, plus the folders install.bat
rem     installed into before (%LOCALAPPDATA%\Kerosene\installs.txt). Only mods folders that already have
rem     Kerosene.asi count, so it never installs anywhere new (unless you paste a folder yourself);
rem   - reads each copy's version from its Kerosene.asi;
rem   - asks GitHub for the newest release (git.kerosene.gg, Kerosene's mirror, when GitHub doesn't answer);
rem   - for older copies only: downloads the zip(s) they need over HTTPS, and checks each against the release's
rem     SHA-256 list (Kerosene-<version>-SHA256SUMS.txt): a download that doesn't match installs nothing;
rem   - runs the new release's own install.bat for each of those copies, so the files go where that version puts
rem     them. Your settings, bookmarks, outfits, saved NPCs and themes stay (they aren't in the zip), and what it
rem     replaces is saved in the Kerosene-backup folder, as install.bat always does;
rem   - never installs an older version over a newer one, and changes nothing when everything is up to date.
rem  Downloads go to %LOCALAPPDATA%\Kerosene\update, through curl.exe (part of Windows 10 1803 and newer, and
rem  Windows 11), and are deleted when it's done. Nothing about you or your PC is sent anywhere: it only downloads.
rem
rem  Options (double-clicking needs none):
rem    update.bat "D:\Games\larp"   only the Kerosene for this folder (the one you start the game from, or the mods
rem                                 folder Kerosene is in); installs it there if it isn't there yet
rem    /check      only show what would be updated (downloads nothing, changes nothing)
rem    /y          don't ask
rem    /nopause    don't wait for a key at the end
rem  Exit code: 0 updated or nothing to update, 1 something failed (it says what), 2 cancelled.
rem =================================================================================================
setlocal EnableExtensions DisableDelayedExpansion
set "VER={VERSION}"
if "%VER:~0,1%"=="{" set "VER=dev"
set "UTMP=%LOCALAPPDATA%\Kerosene\update"
if not defined LOCALAPPDATA set "UTMP=%USERPROFILE%\AppData\Local\Kerosene\update"
rem This file, and its folder. The update can replace this file while it runs (in the Kerosene folder): see
rem :install_next and :end for how it carries on reading the same file until it's done.
set "SELF=%~f0"
for %%I in ("%~dp0.") do set "HERE=%%~fI"

:start
set "YES="
set "NOPAUSE="
set "CHECK="
set "WANT="
set "MODE=auto"
set "RC=0"
:args
if "%~1"=="" goto args_done
if /i "%~1"=="/y" set "YES=1" & shift & goto args
if /i "%~1"=="-y" set "YES=1" & shift & goto args
if /i "%~1"=="/nopause" set "NOPAUSE=1" & shift & goto args
if /i "%~1"=="-nopause" set "NOPAUSE=1" & shift & goto args
if /i "%~1"=="/check" set "CHECK=1" & shift & goto args
if /i "%~1"=="-check" set "CHECK=1" & shift & goto args
set "WANT=%~1"
shift
goto args
:args_done
title Kerosene updater

echo.
echo  Kerosene updater
echo  ================
echo.

set "WORK=%UTMP%\work"
if exist "%WORK%\" rd /s /q "%WORK%" 2>nul
mkdir "%WORK%" 2>nul
if not exist "%WORK%\" goto no_work

rem Downloads use Windows' own curl.exe.
set "CURL=%SystemRoot%\System32\curl.exe"
if not exist "%CURL%" set "CURL="
if not defined CURL for %%C in (curl.exe) do set "CURL=%%~$PATH:C"

rem The installer that finds Kerosene's copies: the one beside this file (in the zip), or the copy in the Kerosene
rem folder (Kerosene\updater\install.bat, beside Kerosene\update.bat). Only one that knows /list and /which counts.
set "DET="
if exist "%HERE%\install.bat" call :det_ok "%HERE%\install.bat"
if not defined DET if exist "%HERE%\updater\install.bat" call :det_ok "%HERE%\updater\install.bat"

rem Double-clicked: first, what to update.
if not defined WANT if not defined YES if not defined CHECK call :start_menu
if "%MODE%"=="quit" goto cancelled
if "%MODE%"=="paste" call :ask_folder
if "%MODE%"=="paste" if not defined WANT goto cancelled

if not defined CHECK call :closed
if "%RC%"=="1" goto end
if defined CHECK if not defined DET goto check_needs_det

rem ---- 1. The newest release ----------------------------------------------------------------------
echo  Asking GitHub for the newest release...
call :release
if not defined REL_VER goto offline
echo    Newest release: Kerosene %REL_VER% (from %REL_FROM%)
echo.

rem ---- 2. Kerosene's copies, and which are older -------------------------------------------------
rem Moved out of its folder (no installer beside it): the new release's installer finds them.
if not defined DET call :fetch vd
if "%RC%"=="1" goto failed
if not defined DET call :det_ok "%Z_VD%\install.bat"
if not defined DET goto bad_zip
set /a N=0
if defined WANT echo  Looking at "%WANT%"...
if not defined WANT echo  Looking for Kerosene on this PC (where install.bat puts it, and where it installed before)...
call :find "%DET%"
if %N%==0 goto none_found
call :states
if defined CHECK goto show_check
if %NTODO%==0 goto all_current

rem ---- 3. Download what the older copies need; the new installer looks again ----------------------
echo.
call :fetch_needed
if "%RC%"=="1" goto failed
rem The new release's installer may know folders this one doesn't: whatever it finds is added.
set "NEWDET="
if defined Z_LARP call :newdet "%Z_LARP%\install.bat"
if not defined NEWDET if defined Z_VD call :newdet "%Z_VD%\install.bat"
if defined WANT goto plan
if not defined NEWDET goto plan
if /i "%NEWDET%"=="%DET%" goto plan
set /a NBEFORE=N
call :find "%NEWDET%"
if %N%==%NBEFORE% goto plan
call :states
call :fetch_needed
if "%RC%"=="1" goto failed

rem ---- 4. Say what will happen, ask, update ------------------------------------------------------
:plan
echo.
call :show
echo.
if defined YES goto go
choice /c YN /n /m " Update now? Y = yes, N = no: "
if errorlevel 2 goto cancelled
:go
call :closed
if "%RC%"=="1" goto end
call :install_all
goto report


rem =================================================================================================
rem  The end
rem =================================================================================================
:report
echo.
echo  ===================================================================================
set /a I=0
:report_next
set /a I+=1
if %I% GTR %N% goto report_done
call :get_copy %I%
call :menu_key "%K%"
if "%S%"=="done" if not "%V%"=="-" echo  Updated %KN%: %VSHOW% to %REL_VER% (menu %KEY%, unless you set your own)
if "%S%"=="done" if "%V%"=="-" echo  Installed %KN%: Kerosene %REL_VER% (menu %KEY%)
if "%S%"=="done" echo      "%M%"
if "%S%"=="failed" echo  FAILED %KN%: "%M%" (install.bat says why above; anything it replaced is in Kerosene-backup)
if "%S%"=="same" echo  Up to date: %KN% ("%M%")
if "%S%"=="newer" echo  Left alone: %KN% has %V%, newer than the newest release ("%M%")
goto report_next
:report_done
echo.
if %NFAIL% GTR 0 set "RC=1"
if %NFAIL% GTR 0 echo  Not everything was updated. Close the game and run update.bat again, or download the newest zip
if %NFAIL% GTR 0 echo  from https://kerosene.gg/download/ and run its install.bat. Help: https://kerosene.gg/support/
if %NFAIL%==0 echo  Done: Kerosene %REL_VER%. Start the game: a message says "Kerosene v%REL_VER% ready".
goto end

:all_current
echo.
call :show
echo.
echo  Everything is up to date: nothing was downloaded or changed.
echo  Kerosene somewhere else too? Run update.bat again and pick [2], or: update.bat "<folder>"
goto end

:show_check
echo.
call :show
echo.
if %NTODO%==0 echo  Everything is up to date.
if %NTODO% GTR 0 echo  Run update.bat without /check to update.
goto end

:none_found
echo.
if defined WANT echo  "%WANT%" isn't a folder Kerosene installs into: paste the folder you start the game from (with
if defined WANT echo  its .exe), or the mods folder Kerosene is in.
if not defined WANT echo  Couldn't find Kerosene on this PC (in the places install.bat puts it, or where it installed before).
if defined YES set "RC=1" & goto end
if defined CHECK set "RC=1" & goto end
choice /c PQ /n /m " P = paste the folder, Q = quit: "
if errorlevel 2 goto cancelled
set "WANT="
call :ask_folder
if not defined WANT goto cancelled
set /a N=0
call :find "%DET%"
if %N%==0 goto none_found
call :states
if %NTODO%==0 goto all_current
goto plan_from_found

:plan_from_found
echo.
call :fetch_needed
if "%RC%"=="1" goto failed
goto plan

:offline
echo    Couldn't get the newest release from GitHub or git.kerosene.gg: no internet, both are down right
echo    now, or no release there has its SHA-256 list yet.
echo  Nothing was changed. Try again later, or download the newest zip from https://kerosene.gg/download/
echo  and run its install.bat.
set "RC=1"
goto end

:check_needs_det
echo  update.bat /check needs install.bat beside it (as in the zip) or in its updater folder (as in the
echo  Kerosene folder). Run update.bat without /check, or from one of those.
set "RC=1"
goto end

:bad_zip
echo    The release's zip has no install.bat that can find Kerosene's copies. Nothing was changed.
set "RC=1"
goto end

:failed
echo  Nothing was changed. Help: https://kerosene.gg/support/
set "RC=1"
goto end

:no_work
echo  Couldn't make "%WORK%" for the downloads. Nothing was changed.
set "RC=1"
goto end

:cancelled
echo.
echo  Cancelled. Nothing was changed.
set "RC=2"
goto end

:end
if not defined NOPAUSE echo.
if not defined NOPAUSE pause
rem Read whole before it runs: the new update.bat (if the update brought one for this file) goes in place last.
(
  if exist "%WORK%\update-new.bat" copy /y "%WORK%\update-new.bat" "%SELF%" >nul 2>&1
  if exist "%WORK%\" rd /s /q "%WORK%" 2>nul
  rd "%UTMP%" 2>nul
  endlocal
  exit /b %RC%
)


rem =================================================================================================
rem  Subroutines
rem =================================================================================================

rem ---- An installer that can find Kerosene's copies (/list and /which, since 0.10.2)? Sets DET. -------
:det_ok
findstr /l /c:":which_layer" "%~1" >nul 2>&1 && set "DET=%~f1"
exit /b 0
:newdet
findstr /l /c:":which_layer" "%~1" >nul 2>&1 && set "NEWDET=%~f1"
exit /b 0

rem ---- Double-clicked: what to update. MODE: auto, paste or quit ------------------------------------
:start_menu
echo  Updates Kerosene to the newest release wherever it's installed on this PC.
echo  Close the game first. Nothing is changed until you say yes.
echo.
echo    [1] Update every copy it finds   (recommended)
echo        Looks for Kerosene where install.bat puts it and where it installed before, and shows
echo        you what it found and which version each copy has before changing anything.
echo.
echo    [2] I'll paste the folder
echo        Only the Kerosene for the folder you paste: the one you start the game from (with its
echo        .exe), or the mods folder Kerosene is in.
echo.
echo    [Q] Quit
echo.
choice /c 12Q /n /m " Press 1, 2 or Q: "
if errorlevel 3 set "MODE=quit" & exit /b 0
if errorlevel 2 set "MODE=paste" & exit /b 0
set "MODE=auto"
echo.
exit /b 0

:ask_folder
echo.
echo  Paste the folder you start the game from (the one with its .exe), or the mods folder Kerosene is
echo  in, then press Enter. Or drag the folder onto this window and press Enter. An empty line quits.
echo.
set "P="
set /p "P= Folder: "
if not defined P exit /b 0
set "P=%P:"=%"
if not defined P exit /b 0
set "WANT=%P%"
echo.
exit /b 0

rem ---- The game must be closed: its files can't be replaced while it runs ---------------------------
:closed
set "PROCS=victory.exe foxhound.exe OceanDrive.exe darner.exe larp.exe vodka.exe MiniXS.exe bandaid.exe"
if defined KEROSENE_UPDATE_PROCS set "PROCS=%KEROSENE_UPDATE_PROCS%"
set "RUNNING="
for %%E in (%PROCS%) do tasklist /nh /fi "imagename eq %%~E" 2>nul | find /i ".exe" >nul && set "RUNNING=%%~E"
if not defined RUNNING exit /b 0
echo  %RUNNING% is running. Close the game first: Kerosene's files can't be replaced while it runs.
if defined YES set "RC=1" & exit /b 1
echo  Close it, then press a key here to go on (or close this window to stop).
pause >nul
echo.
goto closed

rem ---- The newest release with both zips and its SHA-256 list (REL_*): GitHub, else git.kerosene.gg -------
rem Releases are listed (not just "latest", which leaves out pre-releases), and the highest version wins.
:release
for %%V in (VER FROM VD_URL VD_SIZE VD_NAME LARP_URL LARP_SIZE LARP_NAME SUMS_URL SUMS_SIZE SUMS_NAME) do set "REL_%%V="
call :release_from GitHub "https://api.github.com/repos/ACDevkit/Kerosene/releases?per_page=20" github.json
if defined REL_VER exit /b 0
call :release_from "git.kerosene.gg (the mirror)" "https://git.kerosene.gg/api/v1/repos/ACDevKit/Kerosene/releases?limit=20" forgejo.json
exit /b 0

rem %1 the server's name   %2 its list of releases   %3 that list's file in KEROSENE_UPDATE_FEED (the tests)
:release_from
set "KS_JSON=%WORK%\releases.json"
set "KS_FROM=%~1"
if exist "%KS_JSON%" del /f /q "%KS_JSON%" >nul 2>&1
if defined KEROSENE_UPDATE_FEED goto release_feed
call :curl "%~2" "%KS_JSON%" json
goto release_read
:release_feed
copy /y "%KEROSENE_UPDATE_FEED%\%~3" "%KS_JSON%" >nul 2>&1
:release_read
if not exist "%KS_JSON%" exit /b 0
powershell -NoProfile -Command "function K($v) { $m=[regex]::Match([string]$v,'^v?(\d+)\.(\d+)\.(\d+)(?:-([A-Za-z]+)(\d*))?$'); if (-not $m.Success) { return $null }; $t=$m.Groups[4].Value.ToLowerInvariant(); $r=9; if ($t -eq 'alpha') { $r=1 } elseif ($t -eq 'beta') { $r=2 } elseif ($t -eq 'rc') { $r=3 } elseif ($t) { $r=0 }; $n=0; if ($m.Groups[5].Value) { $n=[int]$m.Groups[5].Value }; '{0:D6}.{1:D6}.{2:D6}.{3}.{4:D6}' -f [int]$m.Groups[1].Value,[int]$m.Groups[2].Value,[int]$m.Groups[3].Value,$r,$n }; $feed=$env:KEROSENE_UPDATE_FEED; try { $j=([IO.File]::ReadAllText($env:KS_JSON) | ConvertFrom-Json) } catch { exit }; $best=$null; foreach ($r in @($j)) { if ($r.draft) { continue }; $v=([string]$r.tag_name) -replace '^v',''; $k=K $v; if (-not $k) { continue }; $as=@{}; foreach ($x in @($r.assets)) { if ($x.name) { $as[([string]$x.name).ToLowerInvariant()]=$x } }; $vd=$as[('kerosene-'+$v+'-victory-darner.zip').ToLowerInvariant()]; $lp=$as[('kerosene-'+$v+'-larp.zip').ToLowerInvariant()]; $sm=$as[('kerosene-'+$v+'-sha256sums.txt').ToLowerInvariant()]; if (-not ($vd -and $lp -and $sm)) { continue }; $ok=$true; foreach ($x in @($vd,$lp,$sm)) { if (-not $feed -and -not ([string]$x.browser_download_url).StartsWith('https://')) { $ok=$false } }; if (-not $ok) { continue }; if ((-not $best) -or ([string]::CompareOrdinal($k,$best.k) -gt 0)) { $best=@{k=$k;v=$v;vd=$vd;lp=$lp;sm=$sm} } }; if ($best) { 'REL_VER='+$best.v; 'REL_FROM='+$env:KS_FROM; 'REL_VD_URL='+$best.vd.browser_download_url; 'REL_VD_SIZE='+$best.vd.size; 'REL_VD_NAME='+$best.vd.name; 'REL_LARP_URL='+$best.lp.browser_download_url; 'REL_LARP_SIZE='+$best.lp.size; 'REL_LARP_NAME='+$best.lp.name; 'REL_SUMS_URL='+$best.sm.browser_download_url; 'REL_SUMS_SIZE='+$best.sm.size; 'REL_SUMS_NAME='+$best.sm.name }" > "%WORK%\release.txt" 2>nul
for /f "usebackq tokens=1,* delims==" %%A in (`findstr /b /l /c:"REL_" "%WORK%\release.txt"`) do set "%%A=%%B"
exit /b 0

rem ---- curl.exe: %1 an https address, %2 where to save it, %3 json for a list of releases. CURL_RC: curl's exit code --
:curl
set "CURL_RC=1"
set "CURL_X="
if not defined CURL echo    curl.exe isn't on this PC (Windows 10 1803 and newer have it). Use install.bat from the newest zip.
if not defined CURL exit /b 1
:curl_again
if exist "%~2" del /f /q "%~2" >nul 2>&1
if /i "%~3"=="json" goto curl_json
"%CURL%" -fsSL %CURL_X% --proto =https --proto-redir =https --connect-timeout 20 --retry 2 --max-time 900 -A "Kerosene-updater" -o "%~2" "%~1" 2>"%WORK%\curl.txt"
set "CURL_RC=%ERRORLEVEL%"
goto curl_done
:curl_json
"%CURL%" -fsSL %CURL_X% --proto =https --proto-redir =https --connect-timeout 20 --retry 2 --max-time 60 -A "Kerosene-updater" -H "Accept: application/json" -o "%~2" "%~1" 2>"%WORK%\curl.txt"
set "CURL_RC=%ERRORLEVEL%"
:curl_done
if "%CURL_RC%"=="0" exit /b 0
rem 35: Windows couldn't check whether the certificate was revoked (often an antivirus or a proxy in the way). The
rem certificate itself is still checked, and every download is checked against the release's SHA-256 list.
if "%CURL_RC%"=="35" if not defined CURL_X set "CURL_X=--ssl-no-revoke" & goto curl_again
if exist "%~2" del /f /q "%~2" >nul 2>&1
exit /b 1

rem ---- Ask installer %1 which copies there are (C_KIND/ZIP/ARG/MODS/VER 1..N; a copy already listed isn't added) --
:find
set "LISTF=%WORK%\list-%RANDOM%.txt"
if defined WANT cmd /d /c call "%~1" /which "%WANT%" /nopause > "%LISTF%" 2>nul
if not defined WANT cmd /d /c call "%~1" /list /nopause > "%LISTF%" 2>nul
for /f "usebackq tokens=1-6 delims=|" %%A in ("%LISTF%") do if "%%A"=="KEROSENE-INSTALL" call :add_copy "%%B" "%%C" "%%D" "%%E" "%%F"
title Kerosene updater
exit /b 0

:add_copy
set /a J=0
:add_copy_loop
set /a J+=1
if %J% GTR %N% goto add_copy_new
call set "OLDM=%%C_MODS%J%%%"
if /i "%OLDM%"=="%~4" exit /b 0
goto add_copy_loop
:add_copy_new
set /a N+=1
set "C_KIND%N%=%~1"
set "C_ZIP%N%=%~2"
set "C_ARG%N%=%~3"
set "C_MODS%N%=%~4"
set "C_VER%N%=%~5"
set "C_STATE%N%="
exit /b 0

:get_copy
call set "K=%%C_KIND%1%%"
call set "Z=%%C_ZIP%1%%"
call set "A=%%C_ARG%1%%"
call set "M=%%C_MODS%1%%"
call set "V=%%C_VER%1%%"
call set "S=%%C_STATE%1%%"
set "KN=%K%"
if "%K%"=="mods folder" set "KN=the mods folder you named"
set "VSHOW=%V%"
if "%V%"=="?" set "VSHOW=an unknown version"
if "%V%"=="-" set "VSHOW=nothing"
exit /b 0

rem ---- Each copy against the release: older (or unknown), same, newer, or new (a pasted folder without it) -----
rem      NTODO: copies to update; NEED_VD / NEED_LARP / NEED_ANY: the zips they need ------------------------
:states
set /a I=0, NTODO=0
set "NEED_VD="
set "NEED_LARP="
set "NEED_ANY="
:states_next
set /a I+=1
if %I% GTR %N% exit /b 0
call :get_copy %I%
if not defined S call :cmp "%V%"
if not defined S set "S=%CMP%"
set "C_STATE%I%=%S%"
if "%S%"=="same" goto states_next
if "%S%"=="newer" goto states_next
if "%S%"=="done" goto states_next
set /a NTODO+=1
if /i "%Z%"=="vd" set "NEED_VD=1"
if /i "%Z%"=="larp" set "NEED_LARP=1"
if /i "%Z%"=="any" set "NEED_ANY=1"
goto states_next

:cmp
set "CMP=older"
if "%~1"=="-" set "CMP=new" & exit /b 0
if "%~1"=="?" exit /b 0
set "KS_A=%~1"
set "KS_B=%REL_VER%"
for /f "delims=" %%R in ('powershell -NoProfile -Command "function K($v) { $m=[regex]::Match([string]$v,'^v?(\d+)\.(\d+)\.(\d+)(?:-([A-Za-z]+)(\d*))?$'); if (-not $m.Success) { return $null }; $t=$m.Groups[4].Value.ToLowerInvariant(); $r=9; if ($t -eq 'alpha') { $r=1 } elseif ($t -eq 'beta') { $r=2 } elseif ($t -eq 'rc') { $r=3 } elseif ($t) { $r=0 }; $n=0; if ($m.Groups[5].Value) { $n=[int]$m.Groups[5].Value }; '{0:D6}.{1:D6}.{2:D6}.{3}.{4:D6}' -f [int]$m.Groups[1].Value,[int]$m.Groups[2].Value,[int]$m.Groups[3].Value,$r,$n }; $a=K $env:KS_A; $b=K $env:KS_B; if ((-not $a) -or (-not $b)) { 'older' } else { $c=[string]::CompareOrdinal($a,$b); if ($c -lt 0) { 'older' } elseif ($c -eq 0) { 'same' } else { 'newer' } }" 2^>nul') do set "CMP=%%R"
exit /b 0

rem ---- What was found, and what happens to each -----------------------------------------------------------
:show
echo  Kerosene on this PC:
set /a I=0
:show_next
set /a I+=1
if %I% GTR %N% exit /b 0
call :get_copy %I%
echo.
echo    %KN%: "%M%"
if "%S%"=="older" echo      %VSHOW%: update to %REL_VER%
if "%S%"=="new" echo      Kerosene isn't there yet: this installs %REL_VER%
if "%S%"=="same" echo      %V%: up to date
if "%S%"=="newer" echo      %V%: newer than the newest release, left alone
goto show_next

rem ---- Download, check and unpack the zips the copies to update need (Z_VD, Z_LARP) ----------------------
:fetch_needed
if defined NEED_VD call :fetch vd
if "%RC%"=="1" exit /b 1
if defined NEED_LARP call :fetch larp
if "%RC%"=="1" exit /b 1
rem MiniXS takes either zip: the one already here, or the larp one.
if defined NEED_ANY if not defined Z_VD if not defined Z_LARP call :fetch larp
if "%RC%"=="1" exit /b 1
exit /b 0

rem %1 vd or larp
:fetch
if /i "%~1"=="vd" if defined Z_VD exit /b 0
if /i "%~1"=="larp" if defined Z_LARP exit /b 0
call :fetch_sums
if "%RC%"=="1" exit /b 1
if /i "%~1"=="vd" set "KS_URL=%REL_VD_URL%"
if /i "%~1"=="vd" set "KS_SIZE=%REL_VD_SIZE%"
if /i "%~1"=="vd" set "KS_NAME=%REL_VD_NAME%"
if /i "%~1"=="larp" set "KS_URL=%REL_LARP_URL%"
if /i "%~1"=="larp" set "KS_SIZE=%REL_LARP_SIZE%"
if /i "%~1"=="larp" set "KS_NAME=%REL_LARP_NAME%"
echo  Downloading %KS_NAME%...
call :get "%WORK%\%KS_NAME%"
if "%RC%"=="1" exit /b 1
echo    Checked: it matches the release's SHA-256.
set "KS_ZIP=%WORK%\%KS_NAME%"
set "KS_DIR=%WORK%\%~1"
set "GOT="
for /f "delims=" %%R in ('powershell -NoProfile -Command "function Say($t) { ([string]$t) -replace '[\x00-\x1F\x21\x22\x25\x26\x3C\x3E\x5E\x7C]',' ' }; try { if (Test-Path -LiteralPath $env:KS_DIR) { Remove-Item -LiteralPath $env:KS_DIR -Recurse -Force }; Expand-Archive -LiteralPath $env:KS_ZIP -DestinationPath $env:KS_DIR -Force; 'ok' } catch { Say ('failed: '+$_.Exception.Message) }" 2^>nul') do set "GOT=%%R"
if not "%GOT%"=="ok" echo    Couldn't unpack it. %GOT%
if not "%GOT%"=="ok" set "RC=1" & exit /b 1
if not exist "%KS_DIR%\install.bat" goto fetch_bad
if not exist "%KS_DIR%\mods\Kerosene.asi" goto fetch_bad
rem The zip must hold the version the release says it is.
set "KS_ASI=%KS_DIR%\mods\Kerosene.asi"
set "ZV="
for /f "delims=" %%R in ('powershell -NoProfile -Command "function KV($a) { $t=[Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($a)); $m=[regex]::Match($t,'KEROSENE-VERSION:([0-9A-Za-z.+-]+):'); if ($m.Success) { return $m.Groups[1].Value }; $m=[regex]::Match($t,'\x00v(\d+\.\d+\.\d+(?:-[A-Za-z]+\d*)?)\x00'); if ($m.Success) { return $m.Groups[1].Value }; '?' }; try { KV $env:KS_ASI } catch { '?' }" 2^>nul') do set "ZV=%%R"
if /i not "%ZV%"=="%REL_VER%" echo    Its Kerosene.asi is version %ZV%, not %REL_VER%: not used.
if /i not "%ZV%"=="%REL_VER%" set "RC=1" & exit /b 1
if /i "%~1"=="vd" set "Z_VD=%KS_DIR%"
if /i "%~1"=="larp" set "Z_LARP=%KS_DIR%"
exit /b 0
:fetch_bad
echo    It isn't a Kerosene release zip (no install.bat or mods\Kerosene.asi): not used.
set "RC=1"
exit /b 1

:fetch_sums
if defined KS_SUMS exit /b 0
set "KS_URL=%REL_SUMS_URL%"
set "KS_SIZE=%REL_SUMS_SIZE%"
set "KS_NAME=%REL_SUMS_NAME%"
call :get "%WORK%\%REL_SUMS_NAME%"
if "%RC%"=="1" exit /b 1
set "KS_SUMS=%WORK%\%REL_SUMS_NAME%"
exit /b 0

rem %1 where to save KS_URL (KS_SIZE: its size; KS_SUMS: the SHA-256 list to check it against; KS_NAME: its name there)
:get
set "KS_OUT=%~1"
set "GOT="
if exist "%KS_OUT%.part" del /f /q "%KS_OUT%.part" >nul 2>&1
if defined KEROSENE_UPDATE_FEED goto get_feed
call :curl "%KS_URL%" "%KS_OUT%.part"
if "%CURL_RC%"=="0" goto get_check
echo    Download failed: %KS_NAME%
if exist "%WORK%\curl.txt" for /f "usebackq delims=" %%L in ("%WORK%\curl.txt") do echo    %%L
set "RC=1"
exit /b 1
:get_feed
copy /y "%KS_URL%" "%KS_OUT%.part" >nul 2>&1
:get_check
for /f "delims=" %%R in ('powershell -NoProfile -Command "function Say($t) { ([string]$t) -replace '[\x00-\x1F\x21\x22\x25\x26\x3C\x3E\x5E\x7C]',' ' }; $o=$env:KS_OUT; $p=$o+'.part'; try { if (-not (Test-Path -LiteralPath $p)) { Say 'failed: nothing was downloaded'; exit }; $len=(Get-Item -LiteralPath $p).Length; if ($env:KS_SIZE -and ([long]$env:KS_SIZE -gt 0) -and ($len -ne [long]$env:KS_SIZE)) { Remove-Item -LiteralPath $p -Force; Say ('failed: got '+$len+' bytes, the release lists '+$env:KS_SIZE+' (the download was cut short)'); exit }; if ($env:KS_SUMS) { $want=$null; foreach ($l in [IO.File]::ReadAllLines($env:KS_SUMS)) { $m=[regex]::Match($l.Trim(),'^([0-9a-fA-F]{64})\s+\*?(.+)$'); if ($m.Success -and ($m.Groups[2].Value.Trim() -eq $env:KS_NAME)) { $want=$m.Groups[1].Value.ToLowerInvariant() } }; if (-not $want) { Remove-Item -LiteralPath $p -Force; Say ('failed: '+$env:KS_NAME+' is not in the release''s SHA-256 list'); exit }; $got=(Get-FileHash -Algorithm SHA256 -LiteralPath $p).Hash.ToLowerInvariant(); if ($got -ne $want) { Remove-Item -LiteralPath $p -Force; Say 'failed: its SHA-256 does not match the release''s list (a damaged download, or not the release''s file)'; exit } }; Move-Item -LiteralPath $p -Destination $o -Force; 'ok' } catch { Remove-Item -LiteralPath $p -Force -ErrorAction SilentlyContinue; Say ('failed: '+$_.Exception.Message) }" 2^>nul') do set "GOT=%%R"
if "%GOT%"=="ok" exit /b 0
if not defined GOT set "GOT=failed: PowerShell didn't answer"
echo    Download %GOT%
set "RC=1"
exit /b 1

rem ---- Update every copy marked older or new, each with the new release's own install.bat ------------------
:install_all
set /a I=0, NOK=0, NFAIL=0
:install_next
set /a I+=1
if %I% GTR %N% exit /b 0
call :get_copy %I%
if not "%S%"=="older" if not "%S%"=="new" goto install_next
set "ZD="
if /i "%Z%"=="vd" set "ZD=%Z_VD%"
if /i "%Z%"=="larp" set "ZD=%Z_LARP%"
if /i "%Z%"=="any" set "ZD=%Z_LARP%"
if /i "%Z%"=="any" if not defined ZD set "ZD=%Z_VD%"
echo.
echo  ---- %KN% ------------------------------------------------------------
rem The installer may replace this very file (when it's the Kerosene folder's update.bat), while Windows still reads
rem it line by line. So this block, read whole before it runs, keeps the new one aside and puts this one back;
rem :end puts the new one in place.
(
  copy /y "%SELF%" "%WORK%\update-running.bat" >nul 2>&1
  cmd /d /c call "%ZD%\install.bat" /y /nopause "%A%"
  call set "IRC=%%ERRORLEVEL%%"
  fc /b "%SELF%" "%WORK%\update-running.bat" >nul 2>&1 || copy /y "%SELF%" "%WORK%\update-new.bat" >nul 2>&1
  fc /b "%SELF%" "%WORK%\update-running.bat" >nul 2>&1 || copy /y "%WORK%\update-running.bat" "%SELF%" >nul 2>&1
)
title Kerosene updater
rem Installed only if the copy there is now the release's, byte for byte.
fc /b "%ZD%\mods\Kerosene.asi" "%M%\Kerosene.asi" >nul 2>&1 || set "IRC=1"
if "%IRC%"=="0" set "C_STATE%I%=done"
if "%IRC%"=="0" set /a NOK+=1
if not "%IRC%"=="0" set "C_STATE%I%=failed"
if not "%IRC%"=="0" set /a NFAIL+=1
goto install_next

rem ---- The menu key a layer gets by default -----------------------------------------------------------------
:menu_key
set "KEY=F4"
if "%~1"=="VIctory / foxhound / Ocean Drive" set "KEY=F7"
if "%~1"=="darner" set "KEY=F6"
if "%~1"=="Nerr" set "KEY=F5"
if "%~1"=="mods folder" set "KEY=F7, F6 under darner"
exit /b 0
