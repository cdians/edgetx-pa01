@echo off
REM ============================================
REM  启动官方 EdgeTX v2.12.0 PA01 模拟器（原版 UI）
REM  用途：熟悉 EdgeTX 组件与主题机制，验证 UI 改造思路
REM  注意：这是官方原版代码，看不到我们本地改的深色UI/粉色灯
REM ============================================
cd /d "D:\edgetx\build-tools\companion-installed\bin"

if not exist "D:\edgetx\pa01_sd" mkdir "D:\edgetx\pa01_sd"

start "EdgeTX PA01 Simulator" simulator.exe -r edgetx-pa01 -w folder -s "D:\edgetx\pa01_sd"
exit /b 0
