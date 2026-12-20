@echo off
echo Close the IndexTTS web interface process before training to free GPU memory.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Train-Voice.ps1"
pause
