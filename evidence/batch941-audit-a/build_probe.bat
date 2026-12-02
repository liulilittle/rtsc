@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /EHsc /std:c++20 /utf-8 /MD /I include /I src\ui evidence\batch941-audit-a\gdi_bar_recreate_probe.cpp src\ui\window.cpp src\ui\window_win32.cpp src\ui\window_win32_d2d.cpp src\ui\surface.cpp src\ui\connection_bar.cpp src\clipboard\clipboard.cpp src\clipboard\drop_files.cpp /Fe:evidence\batch941-audit-a\gdi_bar_recreate_probe.exe user32.lib gdi32.lib d2d1.lib dwmapi.lib shell32.lib ole32.lib advapi32.lib
exit /b %ERRORLEVEL%
