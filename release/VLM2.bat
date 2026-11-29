@echo off
rem VLM2.bat - run Jeff Minter's VLM-2 (from the Samsung DVD-N501) in Nuance.
rem
rem   First run: put your DVD-N501 BIOS dump (dvd-n501_xaa_ver1.2.nic11, 2 MB) in this
rem   folder, or drag it onto this file. vlm2run.cof is then built from it once
rem   (make_vlm2run.ps1) and reused after that. Delete vlm2run.cof to rebuild it.
setlocal
cd /d "%~dp0"

if not exist "Nuance.exe" (
  echo Nuance.exe is missing: unzip the whole package into one folder.
  goto fail
)

if exist "vlm2run.cof" if "%~1"=="" goto run

echo Building vlm2run.cof from your DVD-N501 BIOS...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0make_vlm2run.ps1" %1
if errorlevel 1 (
  echo.
  echo vlm2run.cof was not built. See README.txt, "First run".
  goto fail
)

:run
start "" "%~dp0Nuance.exe" "%~dp0vlm2run.cof"
exit /b 0

:fail
echo.
pause
exit /b 1
