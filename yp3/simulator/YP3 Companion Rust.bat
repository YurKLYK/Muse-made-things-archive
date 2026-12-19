@echo off
cd /d "%~dp0companion-rust"
cargo run --release
pause
