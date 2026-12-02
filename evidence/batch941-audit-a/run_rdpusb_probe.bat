@echo off
call evidence\batch941-audit-a\build_usb_probe.bat
echo BUILD_EXIT=%ERRORLEVEL%
evidence\batch941-audit-a\rdpusb_announce_failure_probe.exe
echo RED_EXIT=%ERRORLEVEL%
evidence\batch941-audit-a\rdpusb_announce_success_control.exe
echo CONTROL_EXIT=%ERRORLEVEL%
