@echo off
setlocal
set "DIR=%~dp0"
where py >nul 2>nul
if %errorlevel%==0 (
  py -3 "%DIR%run_tv.py" --debugger %*
) else (
  python "%DIR%run_tv.py" --debugger %*
)
if errorlevel 1 (
  echo.
  pause
)
