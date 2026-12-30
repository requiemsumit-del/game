@echo off
cd /d "%~dp0"
gcc -O2 -Wall -o whack.exe server.c -lws2_32
if errorlevel 1 (echo Build failed. Is GCC installed? & pause & exit /b 1)
start "" http://localhost:8080
whack.exe
pause
