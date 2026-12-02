@echo off
call evidence\batch941-audit-a\build_backoff_probe.bat
echo BUILD_EXIT=%ERRORLEVEL%
evidence\batch941-audit-a\backoff_close_probe.exe
echo RED_EXIT=%ERRORLEVEL%
evidence\batch941-audit-a\backoff_close_probe_control.exe
echo CONTROL_EXIT=%ERRORLEVEL%
