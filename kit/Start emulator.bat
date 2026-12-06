@echo off
rem Opens the Galaxy Tab 3 Lite emulator window
cd /d "%~dp0"
where pythonw >nul 2>nul && (start "" pythonw tools\goyatab.py & exit /b)
where py >nul 2>nul && (start "" py -3 tools\goyatab.py & exit /b)
echo Python 3 was not found. Install it from https://www.python.org/downloads/ and tick "Add python.exe to PATH".
pause
