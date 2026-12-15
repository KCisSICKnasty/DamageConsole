@echo off
setlocal
set "F4SE_SRC=%~f1"
set "PAPYRUS_COMPILER=%~f2"
set "PAPYRUS_IMPORTS=%~f3"
pwsh -NoProfile -File "%~dp0..\..\build.ps1"
exit /b %errorlevel%
