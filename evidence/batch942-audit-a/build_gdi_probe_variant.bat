@echo off
rem arg1 = path to window_win32.cpp variant, arg2 = output exe suffix
call "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /EHsc /std:c++20 /utf-8 /MD /I include /I src\ui evidence\batch942-audit-a\gdi_present_probe.cpp src\ui\window.cpp %~1 src\ui\window_win32_d2d.cpp src\ui\surface.cpp src\ui\connection_bar.cpp src\clipboard\clipboard.cpp src\clipboard\drop_files.cpp /Fe:evidence\batch942-audit-a\gdi_present_probe_%~2.exe user32.lib gdi32.lib d2d1.lib dwmapi.lib shell32.lib ole32.lib advapi32.lib
exit /b %ERRORLEVEL%
