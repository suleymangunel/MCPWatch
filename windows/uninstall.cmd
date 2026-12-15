@echo off
rem Takes the MCPWatch set-up back out of this PC (asks before every change). See common\mcpwatch_setup.py.
rem Windows support 2026-12-11 (ROADMAP 4), tried on a Windows 10 (22H2) PC 2026-12-12. Needs Python 3.9 or newer, installed once:
rem   winget install Python.Python.3.12   (or python.org; the Microsoft Store "python" alias alone is not enough)
setlocal
set "SETUP=%~dp0..\common\mcpwatch_setup.py"
py -3 -c "import sys; sys.exit(sys.version_info < (3, 9))" >nul 2>nul
if not errorlevel 1 goto :py
python -c "import sys; sys.exit(sys.version_info < (3, 9))" >nul 2>nul
if not errorlevel 1 goto :python
echo Python 3.9 or newer was not found. Install it once:  winget install Python.Python.3.12
echo (or from python.org), then run this again.
pause
exit /b 1
:py
py -3 -I "%SETUP%" uninstall %*
goto :end
:python
python -I "%SETUP%" uninstall %*
:end
set "RC=%ERRORLEVEL%"
rem a double-clicked window would close at once: wait for a key so the steps can be read
echo %CMDCMDLINE% | find /i "/c" >nul && pause
exit /b %RC%
