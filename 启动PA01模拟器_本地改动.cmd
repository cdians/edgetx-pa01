@echo off
REM ============================================
REM  Launch locally-built PA01 simulator (dark theme + pink LED + CN)
REM  Binary: D:\edgetx\build\simu\simu.exe
REM  Use: verify UI changes on PC before flashing real hardware
REM ============================================
cd /d "D:\edgetx\build\simu"

if not exist "simu.exe" (
  echo [ERROR] simu.exe not found. Run build_simu_pa01_mingw.cmd first.
  pause
  exit /b 1
)

if not exist "D:\edgetx\simu-settings\RADIO" mkdir "D:\edgetx\simu-settings\RADIO"

REM Lock theme: restore pinned radio.yml (EdgeTX Default = our dark palette).
REM Any theme switch from a previous session is discarded on each launch.
copy /Y "D:\edgetx\simu-settings\RADIO\radio.locked.yml" "D:\edgetx\simu-settings\RADIO\radio.yml" >nul

REM --storage: SD card content (themes/models/images, read-only)
REM --settings: radio settings written to a separate dir, never touching the real SD card
start "EdgeTx Simu - Local Build" simu.exe --storage "D:\edgetx\pa01_sd" --settings "D:\edgetx\simu-settings"
exit /b 0
