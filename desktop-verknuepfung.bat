@echo off
rem ==========================================================================================
rem  Legt auf dem Desktop die Verknuepfung "Voxel" an, die rebuild.bat startet
rem  (aktualisieren, bauen, starten). Einmal per Doppelklick ausfuehren.
rem
rem  Optionen werden an rebuild.bat weitergegeben, z. B.:
rem    desktop-verknuepfung.bat --fly
rem ==========================================================================================
setlocal
set "VOX_ZIEL=%~dp0rebuild.bat"
set "VOX_ORDNER=%~dp0."
set "VOX_ICON=%~dp0windows\voxel.ico"
set "VOX_ARGS=%*"
if not exist "%VOX_ZIEL%" goto fehler

powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$desk = [Environment]::GetFolderPath('Desktop');" ^
  "$lnk = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path $desk 'Voxel.lnk'));" ^
  "$lnk.TargetPath = $env:VOX_ZIEL;" ^
  "$lnk.Arguments = $env:VOX_ARGS;" ^
  "$lnk.WorkingDirectory = (Resolve-Path $env:VOX_ORDNER).Path;" ^
  "$lnk.IconLocation = $env:VOX_ICON + ',0';" ^
  "$lnk.Description = 'Voxel: aktualisieren, bauen und starten';" ^
  "$lnk.Save();" ^
  "Write-Host ('Verknuepfung angelegt: ' + $lnk.FullName)"
if errorlevel 1 goto fehler
if not defined CI pause
exit /b 0

:fehler
echo FEHLER: Die Verknuepfung konnte nicht angelegt werden.
if not defined CI pause
exit /b 1
