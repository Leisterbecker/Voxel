@echo off
rem ==========================================================================================
rem  Voxel: aktualisieren (git pull), bauen und starten.
rem
rem  Aufruf (Doppelklick oder aus Eingabeaufforderung / PowerShell):
rem    rebuild.bat [clean] [vs] [nopull] [nostart] [Optionen fuer voxelgame]
rem
rem    clean    Build-Ordner vorher loeschen (kompletter Neubau, laedt Bibliotheken neu)
rem    vs       Visual-Studio-Projekt (Preset windows-release) statt Ninja (windows-ninja)
rem    nopull   ohne git pull
rem    nostart  nur bauen, nicht starten
rem
rem  Alles andere geht an das Spiel, z. B.:  rebuild.bat --fly --hour 18
rem  Werte mit Komma in Anfuehrungszeichen:  rebuild.bat --pos "619,16,700"
rem ==========================================================================================

rem git pull kann diese Datei aendern, waehrend cmd sie noch liest. Deshalb laeuft eine Kopie.
if /i "%~1"=="__kopie" goto start
copy /y "%~f0" "%TEMP%\voxel-rebuild.bat" >nul
call "%TEMP%\voxel-rebuild.bat" __kopie "%~dp0." %* && exit /b 0 || exit /b 1

:start
setlocal EnableExtensions
set "REPO=%~f2"
shift
shift

set "CLEAN="
set "NOPULL="
set "NOSTART="
set "PRESET=windows-ninja"
set "SPIELARGS="
:args
if "%~1"=="" goto args_done
if /i "%~1"=="clean"   (set "CLEAN=1"   & goto args_next)
if /i "%~1"=="vs"      (set "PRESET=windows-release" & goto args_next)
if /i "%~1"=="nopull"  (set "NOPULL=1"  & goto args_next)
if /i "%~1"=="nostart" (set "NOSTART=1" & goto args_next)
set SPIELARGS=%SPIELARGS% %1
:args_next
shift
goto args
:args_done

cd /d "%REPO%"
if errorlevel 1 goto fehler_ordner
echo Projektordner: %CD%

rem ---------------------------------------------------------------- 1. Aktualisieren
if defined NOPULL goto pull_done
where git >nul 2>nul
if errorlevel 1 goto fehler_git
echo.
echo === [1/4] git pull
rem Der Hauptbranch heisst seit 2026-12-17 "main" (vorher claude/micro-voxel-engine): einmalig umstellen.
set "VOX_BRANCH="
for /f "delims=" %%b in ('git rev-parse --abbrev-ref HEAD') do set "VOX_BRANCH=%%b"
if /i "%VOX_BRANCH%"=="claude/micro-voxel-engine" (
    echo Hauptbranch heisst jetzt "main" - wechsle einmalig dorthin.
    git fetch origin main
    if errorlevel 1 goto fehler_pull
    git checkout -B main --track origin/main
    if errorlevel 1 goto fehler_pull
)
git pull --ff-only
if errorlevel 1 goto fehler_pull
:pull_done
git log -1 --format="Stand: %%h %%s"

rem ---------------------------------------------------------------- 2. Umgebung
echo.
echo === [2/4] Umgebung
if not defined VULKAN_SDK goto fehler_vulkan
echo Vulkan SDK: %VULKAN_SDK%
if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" goto env_ok
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto fehler_vs
set "VSPATH="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH goto fehler_vs
echo Visual Studio: %VSPATH%
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" goto fehler_vs
:env_ok
where cmake >nul 2>nul
if errorlevel 1 goto fehler_cmake
for /f "tokens=3" %%v in ('cmake --version') do (set "CMAKEVER=%%v" & goto cmakever_done)
:cmakever_done
echo CMake: %CMAKEVER%
if /i "%PRESET%"=="windows-release" goto tools_ok
where ninja >nul 2>nul
if errorlevel 1 goto fehler_ninja
:tools_ok

rem ---------------------------------------------------------------- 3. Bauen
if not defined CLEAN goto clean_done
if not exist build goto clean_done
echo.
echo Loesche den Build-Ordner ...
rmdir /s /q build
if exist build goto fehler_clean
:clean_done
echo.
echo === [3/4] Konfigurieren und bauen, Preset %PRESET%
cmake --preset %PRESET%
if errorlevel 1 goto fehler_build
cmake --build --preset %PRESET%
if errorlevel 1 goto fehler_build

set "EXE=build\ninja-win\voxelgame.exe"
if /i "%PRESET%"=="windows-release" set "EXE=build\vs\Release\voxelgame.exe"
if not exist "%EXE%" goto fehler_exe
echo Fertig: %CD%\%EXE%
if defined NOSTART exit /b 0

rem ---------------------------------------------------------------- 4. Starten
echo.
echo === [4/4] Starte %EXE%%SPIELARGS%
"%EXE%"%SPIELARGS%
if errorlevel 1 goto fehler_spiel
exit /b 0

rem ---------------------------------------------------------------- Fehlermeldungen
:fehler_ordner
echo FEHLER: Projektordner "%REPO%" nicht gefunden.
goto fehler
:fehler_git
echo FEHLER: git wurde nicht gefunden. Git fuer Windows installieren: winget install Git.Git
goto fehler
:fehler_pull
echo FEHLER: git pull ist fehlgeschlagen. Haeufigste Ursache: lokale Aenderungen.
echo Anzeigen mit "git status". Ohne Aktualisieren bauen: rebuild.bat nopull
goto fehler
:fehler_vulkan
echo FEHLER: VULKAN_SDK ist nicht gesetzt. Vulkan SDK von https://vulkan.lunarg.com installieren
echo und danach ein neues Fenster oeffnen bzw. neu anmelden.
goto fehler
:fehler_vs
echo FEHLER: Keine Visual-Studio-Installation mit C++-Werkzeugen fuer x64 gefunden.
echo Im Visual Studio Installer die Arbeitsauslastung "Desktopentwicklung mit C++" installieren.
goto fehler
:fehler_cmake
echo FEHLER: cmake wurde nicht gefunden. Im Visual Studio Installer "C++-CMake-Tools fuer Windows"
echo installieren oder: winget install Kitware.CMake
goto fehler
:fehler_ninja
echo FEHLER: ninja wurde nicht gefunden. Im Visual Studio Installer "C++-CMake-Tools fuer Windows"
echo installieren oder mit dem Visual-Studio-Projekt bauen: rebuild.bat vs
goto fehler
:fehler_clean
echo FEHLER: Der Build-Ordner liess sich nicht loeschen. Laeuft voxelgame.exe noch oder ist
echo der Ordner in Visual Studio geoeffnet?
goto fehler
:fehler_build
echo FEHLER: Konfigurieren oder Bauen ist fehlgeschlagen, siehe Meldungen oben.
echo Tipp: rebuild.bat clean baut komplett neu.
goto fehler
:fehler_exe
echo FEHLER: %EXE% wurde nicht erzeugt.
goto fehler
:fehler_spiel
echo FEHLER: voxelgame wurde mit Fehlercode %errorlevel% beendet.
goto fehler

:fehler
rem Fenster offen lassen, damit die Meldung bei Doppelklick lesbar bleibt (nicht in der CI).
if not defined CI pause
exit /b 1
