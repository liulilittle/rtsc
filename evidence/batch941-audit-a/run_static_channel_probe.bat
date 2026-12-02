@echo off
call evidence\batch941-audit-a\build_static_probe.bat
echo BUILD_EXIT=%ERRORLEVEL%
evidence\batch941-audit-a\static_channel_reconnect_probe.exe
echo RED_EXIT=%ERRORLEVEL%
call evidence\batch941-audit-a\build_static_control.bat
echo CONTROL_BUILD_EXIT=%ERRORLEVEL%
evidence\batch941-audit-a\static_channel_reconnect_probe_control.exe
echo CONTROL_EXIT=%ERRORLEVEL%
