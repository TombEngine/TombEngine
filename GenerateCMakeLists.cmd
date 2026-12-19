@echo off
rem Runs Tools\CMake\GenerateCMakeLists.ps1 with PowerShell 7 if installed, otherwise Windows PowerShell.
where pwsh >nul 2>nul
if %errorlevel% equ 0 (
    pwsh -NoProfile -ExecutionPolicy Bypass -File "%~dp0Tools\CMake\GenerateCMakeLists.ps1" %*
) else (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Tools\CMake\GenerateCMakeLists.ps1" %*
)
exit /b %errorlevel%
