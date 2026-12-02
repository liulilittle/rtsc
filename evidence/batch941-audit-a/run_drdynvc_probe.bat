@echo off
call evidence\batch941-audit-a\build_dvc_probe.bat
echo BUILD_EXIT=%ERRORLEVEL%
evidence\batch941-audit-a\drdynvc_reliable_failure_probe.exe
echo RED_EXIT=%ERRORLEVEL%
evidence\batch941-audit-a\drdynvc_reliable_success_control.exe
echo CONTROL_EXIT=%ERRORLEVEL%
