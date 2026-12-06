@echo off
setlocal
set "DIR=%~dp0"
where py >nul 2>nul
if %errorlevel%==0 (
  py -3 "%DIR%run_tv.py" %*
) else (
  python "%DIR%run_tv.py" %*
)
if errorlevel 1 (
  echo.
  echo AliSimulator exited with an error. If packages are missing, run:
  echo   pip install -r "%DIR%requirements.txt"
  pause
)
