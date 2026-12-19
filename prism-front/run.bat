@echo off
rem Prism Front launcher: run the built exe if present, otherwise build & run.
setlocal
cd /d "%~dp0"
if exist "target\release\prism-front.exe" (
    start "" "target\release\prism-front.exe"
) else (
    cargo run --release -p prism-front-app
)
endlocal
